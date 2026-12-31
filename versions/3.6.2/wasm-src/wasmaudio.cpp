//=============================================================================
//  Clean-room WebAudio Driver for MuseScore (WebAssembly)
//  SPDX-License-Identifier: GPL-2.0-only
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//  Licensed under the GNU General Public License version 2.0 only.
//=============================================================================

#include "wasmaudio.h"
#include "mscore/seq.h"
#include "audio/midi/msynthesizer.h"
#include "libmscore/mscore.h"

#include <QAbstractEventDispatcher>
#include <emscripten.h>
#include <math.h>

namespace Ms {

namespace {

EM_JS(void, wasm_audio_js_init, (int targetSampleRate), {
      if (typeof window === 'undefined' || window.__ms3Audio) return;

      const st = {
            sampleRate: targetSampleRate || 44100,
            ctx: null,
            workletNode: null,
            scriptNode: null,
            initializingWorklet: false,
            pendingChunks: [],
            readOffset: 0,
            pendingFrames: 0,
            workletPushedFrames: 0,
            workletConsumedFrames: 0,
            flushEpoch: 0,
            active: false,
            lastSimDrainMs: 0
      };
      window.__ms3Audio = st;

      function wakeQt() {
            if (window.__qcanvas2dWake) {
                  const w = window.__qcanvas2dWake;
                  window.__qcanvas2dWake = null;
                  w();
            }
      }
      st.wakeQt = wakeQt;

      function attachScriptProcessorFallback(ctx) {
            if (st.scriptNode || st.workletNode) return;
            try {
                  const node = ctx.createScriptProcessor(1024, 0, 2);
                  node.onaudioprocess = function(ev) {
                        const outL = ev.outputBuffer.getChannelData(0);
                        const outR = ev.outputBuffer.getChannelData(1);
                        const n = outL.length;
                        let written = 0;
                        while (written < n && st.pendingChunks.length > 0) {
                              const head = st.pendingChunks[0];
                              const headFrames = (head.length >> 1);
                              const avail = headFrames - st.readOffset;
                              const take = Math.min(n - written, avail);
                              let srcIdx = st.readOffset << 1;
                              for (let i = 0; i < take; i++) {
                                    outL[written + i] = head[srcIdx++];
                                    outR[written + i] = head[srcIdx++];
                              }
                              written += take;
                              st.readOffset += take;
                              st.pendingFrames -= take;
                              if (st.readOffset >= headFrames) {
                                    st.pendingChunks.shift();
                                    st.readOffset = 0;
                              }
                        }
                        if (st.pendingFrames < 0) st.pendingFrames = 0;
                        for (let i = written; i < n; i++) {
                              outL[i] = 0.0;
                              outR[i] = 0.0;
                        }
                        if (st.active && st.pendingFrames < 2560) {
                              wakeQt();
                        }
                  };
                  node.connect(ctx.destination);
                  st.scriptNode = node;
            } catch (err) {
                  console.warn('[ms3-audio] ScriptProcessor fallback failed:', err);
            }
      }

      function forwardPendingToWorklet() {
            if (!st.workletNode || !st.ctx || st.ctx.state !== 'running') return;
            while (st.pendingChunks.length > 0) {
                  let chunk = st.pendingChunks.shift();
                  if (st.readOffset > 0) {
                        chunk = chunk.slice(st.readOffset << 1);
                        st.readOffset = 0;
                  }
                  const f = chunk.length >> 1;
                  if (f > 0) {
                        st.workletPushedFrames += f;
                        st.workletNode.port.postMessage({ cmd: 'push', epoch: st.flushEpoch, samples: chunk }, [chunk.buffer]);
                  }
            }
            st.pendingFrames = 0;
      }
      st.forwardPendingToWorklet = forwardPendingToWorklet;

      function initAudioGraph() {
            const AC = window.AudioContext || window.webkitAudioContext;
            if (!AC) return;

            if (!st.ctx) {
                  try {
                        st.ctx = new AC({ sampleRate: st.sampleRate, latencyHint: 'interactive' });
                  } catch (_) {
                        try { st.ctx = new AC(); } catch (e2) { return; }
                  }
                  if (st.ctx && st.ctx.sampleRate > 0) {
                        st.sampleRate = st.ctx.sampleRate | 0;
                  }
                  if (st.ctx && st.ctx.addEventListener) {
                        st.ctx.addEventListener('statechange', () => {
                              if (st.ctx && st.ctx.state === 'running') {
                                    forwardPendingToWorklet();
                                    if (st.active) wakeQt();
                              }
                        });
                  }
            }

            const ctx = st.ctx;
            if (ctx.state === 'suspended') {
                  ctx.resume().catch(() => {});
            }

            if (st.workletNode || st.scriptNode || st.initializingWorklet) return;

            if (ctx.audioWorklet && typeof Blob !== 'undefined' && typeof URL !== 'undefined') {
                  st.initializingWorklet = true;
                  const workletSrc = [
                        'class Ms3PcmProcessor extends AudioWorkletProcessor {',
                        '  constructor() {',
                        '    super();',
                        '    this.queue = [];',
                        '    this.readOffset = 0;',
                        '    this.queuedFrames = 0;',
                        '    this.consumedFrames = 0;',
                        '    this.epoch = 0;',
                        '    this.framesSinceReport = 0;',
                        '    this.lowNotified = false;',
                        '    this.port.onmessage = (e) => {',
                        '      const d = e.data;',
                        '      if (!d) return;',
                        '      if (d.cmd === "push" && d.samples) {',
                        '        if (typeof d.epoch === "number" && d.epoch < this.epoch) return;',
                        '        const f = d.samples.length >> 1;',
                        '        if (f > 0) {',
                        '          this.queue.push(d.samples);',
                        '          this.queuedFrames += f;',
                        '          if (this.queuedFrames >= 2560) this.lowNotified = false;',
                        '        }',
                        '      } else if (d.cmd === "flush") {',
                        '        this.queue.length = 0;',
                        '        this.readOffset = 0;',
                        '        this.queuedFrames = 0;',
                        '        this.consumedFrames = 0;',
                        '        if (typeof d.epoch === "number") this.epoch = d.epoch;',
                        '        this.lowNotified = false;',
                        '        this.port.postMessage({ epoch: this.epoch, consumed: 0, needPump: true });',
                        '      }',
                        '    };',
                        '  }',
                        '  process(inputs, outputs) {',
                        '    const out = outputs[0];',
                        '    if (!out || out.length < 2) return true;',
                        '    const outL = out[0];',
                        '    const outR = out[1];',
                        '    const n = outL.length;',
                        '    let written = 0;',
                        '    while (written < n && this.queue.length > 0) {',
                        '      const head = this.queue[0];',
                        '      const headFrames = head.length >> 1;',
                        '      const avail = headFrames - this.readOffset;',
                        '      const take = Math.min(n - written, avail);',
                        '      let srcIdx = this.readOffset << 1;',
                        '      for (let i = 0; i < take; i++) {',
                        '        outL[written + i] = head[srcIdx++];',
                        '        outR[written + i] = head[srcIdx++];',
                        '      }',
                        '      written += take;',
                        '      this.readOffset += take;',
                        '      this.queuedFrames -= take;',
                        '      this.consumedFrames += take;',
                        '      if (this.readOffset >= headFrames) {',
                        '        this.queue.shift();',
                        '        this.readOffset = 0;',
                        '      }',
                        '    }',
                        '    for (let i = written; i < n; i++) {',
                        '      outL[i] = 0.0;',
                        '      outR[i] = 0.0;',
                        '    }',
                        '    this.framesSinceReport += n;',
                        '    const low = this.queuedFrames < 2560;',
                        '    if ((low && !this.lowNotified) || this.framesSinceReport >= 512) {',
                        '      if (low) this.lowNotified = true;',
                        '      this.framesSinceReport = 0;',
                        '      this.port.postMessage({ epoch: this.epoch, consumed: this.consumedFrames, needPump: low });',
                        '    }',
                        '    return true;',
                        '  }',
                        '}',
                        'registerProcessor("ms3-pcm-processor", Ms3PcmProcessor);'
                  ].join('\n');

                  const blobUrl = URL.createObjectURL(new Blob([workletSrc], { type: 'application/javascript' }));
                  ctx.audioWorklet.addModule(blobUrl).then(() => {
                        URL.revokeObjectURL(blobUrl);
                        const node = new AudioWorkletNode(ctx, 'ms3-pcm-processor', {
                              numberOfInputs: 0,
                              numberOfOutputs: 1,
                              outputChannelCount: [2]
                        });
                        node.port.onmessage = (e) => {
                              const d = e.data;
                              if (!d || d.epoch !== st.flushEpoch) return;
                              st.workletConsumedFrames = d.consumed | 0;
                              if (d.needPump && st.active) {
                                    wakeQt();
                              }
                        };
                        node.connect(ctx.destination);
                        st.workletNode = node;
                        st.initializingWorklet = false;
                        forwardPendingToWorklet();
                  }).catch((err) => {
                        URL.revokeObjectURL(blobUrl);
                        st.initializingWorklet = false;
                        console.warn('[ms3-audio] AudioWorklet unavailable, falling back to ScriptProcessor:', err);
                        attachScriptProcessorFallback(ctx);
                  });
            } else {
                  attachScriptProcessorFallback(ctx);
            }
      }

      st.ensureRunning = initAudioGraph;

      const gestureEvents = ['pointerdown', 'mousedown', 'keydown', 'touchstart'];
      const onGesture = () => {
            initAudioGraph();
            if (st.ctx && st.ctx.state === 'running' && (st.workletNode || st.scriptNode)) {
                  for (const ev of gestureEvents) {
                        window.removeEventListener(ev, onGesture, true);
                  }
            }
      };
      for (const ev of gestureEvents) {
            window.addEventListener(ev, onGesture, true);
      }

      // Eagerly create the AudioContext and register the AudioWorklet module at boot
      // so the first user gesture only needs ctx.resume().
      initAudioGraph();
});

EM_JS(void, wasm_audio_js_ensure_running, (), {
      if (typeof window === 'undefined') return;
      const st = window.__ms3Audio;
      if (st && st.ensureRunning) st.ensureRunning();
});

EM_JS(void, wasm_audio_js_set_active, (int active), {
      if (typeof window === 'undefined') return;
      const st = window.__ms3Audio;
      if (!st) return;
      const next = !!active;
      if (next && !st.active) st.lastSimDrainMs = Date.now();
      st.active = next;
});

EM_JS(int, wasm_audio_js_get_sample_rate, (), {
      if (typeof window === 'undefined' || !window.__ms3Audio) return 44100;
      return (window.__ms3Audio.sampleRate | 0) || 44100;
});

EM_JS(int, wasm_audio_js_queued_frames, (), {
      if (typeof window === 'undefined') return 0;
      const st = window.__ms3Audio;
      if (!st) return 0;

      if (st.workletNode && st.ctx && st.ctx.state === 'running') {
            return Math.max(0, (st.workletPushedFrames - st.workletConsumedFrames) | 0);
      }
      if (st.scriptNode && st.ctx && st.ctx.state === 'running') {
            return st.pendingFrames | 0;
      }

      // If WebAudio is not actively draining (e.g. headless Node test or pre-gesture),
      // drain simulated queue at wall-clock sampleRate so transport & cursor advance naturally.
      if (st.pendingFrames > 0) {
            const now = Date.now();
            const dt = st.lastSimDrainMs > 0 ? (now - st.lastSimDrainMs) : 0;
            if (dt > 0) {
                  const drained = Math.floor((dt * st.sampleRate) / 1000);
                  if (drained > 0) {
                        st.lastSimDrainMs = now;
                        let rem = drained;
                        while (rem > 0 && st.pendingChunks.length > 0) {
                              const head = st.pendingChunks[0];
                              const avail = (head.length >> 1) - st.readOffset;
                              if (rem >= avail) {
                                    rem -= avail;
                                    st.pendingChunks.shift();
                                    st.readOffset = 0;
                              } else {
                                    st.readOffset += rem;
                                    rem = 0;
                              }
                        }
                        st.pendingFrames = Math.max(0, st.pendingFrames - drained);
                  }
            } else if (st.lastSimDrainMs === 0) {
                  st.lastSimDrainMs = now;
            }
      }
      return st.pendingFrames | 0;
});

EM_JS(void, wasm_audio_js_push, (const float* interleavedPtr, int frames), {
      if (typeof window === 'undefined') return;
      const st = window.__ms3Audio;
      if (!st || frames <= 0 || !interleavedPtr) return;

      const sampleCount = frames << 1;
      const startIdx = interleavedPtr >> 2;
      const chunk = new Float32Array(sampleCount);
      chunk.set(HEAPF32.subarray(startIdx, startIdx + sampleCount));

      if (typeof window.__ms3OnAudioChunk === 'function') {
            try { window.__ms3OnAudioChunk(chunk, frames); } catch (_) {}
      }

      if (st.workletNode && st.ctx && st.ctx.state === 'running') {
            if (st.pendingChunks.length > 0) st.forwardPendingToWorklet();
            st.workletPushedFrames += frames;
            st.workletNode.port.postMessage({ cmd: 'push', epoch: st.flushEpoch, samples: chunk }, [chunk.buffer]);
      } else {
            if (st.pendingFrames === 0) st.lastSimDrainMs = Date.now();
            st.pendingChunks.push(chunk);
            st.pendingFrames += frames;
            // Cap pre-gesture pending buffer to ~100ms so first gesture plays fresh audio
            while (st.pendingFrames > 4608 && st.pendingChunks.length > 1) {
                  const dropped = st.pendingChunks.shift();
                  const droppedFrames = (dropped.length >> 1) - st.readOffset;
                  st.readOffset = 0;
                  st.pendingFrames = Math.max(0, st.pendingFrames - droppedFrames);
            }
      }
});

EM_JS(void, wasm_audio_js_flush, (), {
      if (typeof window === 'undefined') return;
      const st = window.__ms3Audio;
      if (!st) return;
      st.flushEpoch = (st.flushEpoch + 1) | 0;
      st.pendingChunks.length = 0;
      st.readOffset = 0;
      st.pendingFrames = 0;
      st.workletPushedFrames = 0;
      st.workletConsumedFrames = 0;
      st.lastSimDrainMs = Date.now();
      if (st.workletNode) {
            st.workletNode.port.postMessage({ cmd: 'flush', epoch: st.flushEpoch });
      }
});

} // namespace

WasmAudioDriver::WasmAudioDriver(Seq* s)
   : Driver(s)
   , _state(Transport::STOP)
   , _sampleRate(44100)
   , _tailFramesRemaining(0)
   , _running(false)
   , _inPump(false)
   , _inProcess(false)
   , _jsActive(false)
      {
      }

WasmAudioDriver::~WasmAudioDriver()
      {
      stop();
      }

bool WasmAudioDriver::init(bool)
      {
      wasm_audio_js_init(_sampleRate);
      return true;
      }

bool WasmAudioDriver::start(bool)
      {
      if (_running)
            return true;
      if (auto* disp = QAbstractEventDispatcher::instance()) {
            _awakeConn = QObject::connect(disp, &QAbstractEventDispatcher::awake, [this]() { pumpAudio(); });
            _blockConn = QObject::connect(disp, &QAbstractEventDispatcher::aboutToBlock, [this]() { pumpAudio(); });
            }
      _running = true;
      return true;
      }

bool WasmAudioDriver::stop()
      {
      if (!_running)
            return true;
      _state = Transport::STOP;
      _running = false;
      QObject::disconnect(_awakeConn);
      QObject::disconnect(_blockConn);
      wasm_audio_js_flush();
      if (_jsActive) {
            _jsActive = false;
            wasm_audio_js_set_active(0);
            }
      return true;
      }

void WasmAudioDriver::startTransport()
      {
      _state = Transport::PLAY;
      const int minTail = (_sampleRate * 3) / 2;
      if (_tailFramesRemaining < minTail)
            _tailFramesRemaining = minTail;
      wasm_audio_js_ensure_running();
      }

void WasmAudioDriver::stopTransport()
      {
      _state = Transport::STOP;
      // Flush buffered audio immediately on user Stop, but let the final chord play out
      // naturally if Seq::process() itself reached the end of the score.
      if (!_inProcess)
            wasm_audio_js_flush();
      }

void WasmAudioDriver::seekTransport(int)
      {
      if (!_inProcess)
            wasm_audio_js_flush();
      }

void WasmAudioDriver::pumpAudio()
      {
      if (!_running || _inPump || !seq)
            return;

      const int actualRate = wasm_audio_js_get_sample_rate();
      if (actualRate >= 8000 && actualRate <= 192000 && actualRate != _sampleRate) {
            _sampleRate = actualRate;
            MScore::sampleRate = actualRate;
            if (seq->synti()) {
                  seq->synti()->setSampleRate(float(actualRate));
                  seq->synti()->init();
                  }
            }

      const bool transportPlaying = (_state == Transport::PLAY);
      const bool seqPlaying = seq->isPlaying();
      const bool hasPending = seq->hasPendingAudioWork();

      if (transportPlaying || seqPlaying || hasPending) {
            const int minTail = (_sampleRate * 3) / 2;
            if (_tailFramesRemaining < minTail)
                  _tailFramesRemaining = minTail;
            if (hasPending)
                  wasm_audio_js_ensure_running();
            }

      if (!transportPlaying && !seqPlaying && !hasPending && _tailFramesRemaining <= 0) {
            if (_jsActive) {
                  _jsActive = false;
                  wasm_audio_js_set_active(0);
                  }
            return;
            }

      _inPump = true;
      if (!_jsActive) {
            _jsActive = true;
            wasm_audio_js_set_active(1);
            }

      // ~93ms cushion during continuous score playback; ~46ms low-latency cushion for note preview
      const int targetFrames = (transportPlaying || seqPlaying) ? 4096 : 2048;
      static constexpr unsigned CHUNK = 512;
      float buf[CHUNK * 2];

      int queued = wasm_audio_js_queued_frames();
      int chunksThisTurn = 0;

      while (queued < targetFrames && chunksThisTurn < 12) {
            _inProcess = true;
            seq->process(CHUNK, buf);
            _inProcess = false;

            float peak = 0.0f;
            for (unsigned i = 0; i < CHUNK * 2; ++i) {
                  const float a = fabsf(buf[i]);
                  if (a > peak)
                        peak = a;
                  }

            if (peak > 1e-5f) {
                  const int activeTail = _sampleRate / 2;
                  if (_tailFramesRemaining < activeTail)
                        _tailFramesRemaining = activeTail;
                  }
            else if (_state != Transport::PLAY && !seq->isPlaying() && !seq->hasPendingAudioWork()) {
                  _tailFramesRemaining -= static_cast<int>(CHUNK);
                  if (_tailFramesRemaining < 0)
                        _tailFramesRemaining = 0;
                  }

            wasm_audio_js_push(buf, static_cast<int>(CHUNK));
            queued += static_cast<int>(CHUNK);
            ++chunksThisTurn;

            if (_state != Transport::PLAY && !seq->isPlaying() && !seq->hasPendingAudioWork() && _tailFramesRemaining <= 0)
                  break;
            }

      _inPump = false;
      }

} // namespace Ms
