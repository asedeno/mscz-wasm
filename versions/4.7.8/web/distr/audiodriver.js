// SPDX-License-Identifier: GPL-3.0-only
async function URLFromFiles(files) {
    const texts = await Promise.all(files.map((file) => fetch(file).then((r) => r.text())));
    return URL.createObjectURL(new Blob([texts.join("\n")], { type: "application/javascript" }));
}

let AudioDriver = (function () {
    let audioContext = null;
    let processor = null;

    var api = {
        inited: false,
        onInited: null,

        setup: async function(config, rpcPort, audio_context, museAudioUrl) {
            audioContext = audio_context || new AudioContext();
            try {
                const code = await URLFromFiles([
                    museAudioUrl || './MuseAudio.js',
                    './distr/audio_worklet_processor.js'
                ]);
                await audioContext.audioWorklet.addModule(code);
                URL.revokeObjectURL(code);
                processor = new AudioWorkletNode(audioContext, 'musedriver-processor', {
                    numberOfInputs: 0,
                    numberOfOutputs: 1,
                    outputChannelCount: [2],
                });
            } catch (error) {
                console.error(error);
                return;
            }

            processor.port.onmessage = function(event) {
                if (event.data.type === "DRIVER_INITED") {
                    api.inited = true;
                    if (api.onInited) api.onInited();
                }
            };

            processor.port.postMessage({
                type: 'INITIALIZE_DRIVER',
                config,
                rpcPort,
                options: {}
            }, [rpcPort]);
        },

        outputSpec: function() {
            return {
                sampleRate: audioContext.sampleRate,
                samplesPerChannel: Math.max(Math.round(audioContext.baseLatency * audioContext.sampleRate), 128),
                audioChannelCount: audioContext.destination.channelCount
            };
        },

        open: function() { processor.connect(audioContext.destination); audioContext.resume(); },
        resume: function() { audioContext.resume(); },
        suspend: function() { audioContext.suspend(); },
        close: function() { processor.disconnect(); }
    };

    return api;
})();

export default AudioDriver;
