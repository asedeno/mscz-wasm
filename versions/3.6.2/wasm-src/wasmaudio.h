//=============================================================================
//  Clean-room WebAudio Driver for MuseScore (WebAssembly)
//  SPDX-License-Identifier: GPL-2.0-only
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//  Licensed under the GNU General Public License version 2.0 only.
//=============================================================================

#ifndef __WASMAUDIO_H__
#define __WASMAUDIO_H__

#include <QObject>
#include "audio/drivers/driver.h"

namespace Ms {

class WasmAudioDriver : public Driver {
      Transport _state;
      int _sampleRate;
      int _tailFramesRemaining;
      bool _running;
      bool _inPump;
      bool _inProcess;
      bool _jsActive;
      QMetaObject::Connection _awakeConn;
      QMetaObject::Connection _blockConn;

   public:
      explicit WasmAudioDriver(Seq* s);
      ~WasmAudioDriver() override;

      bool init(bool hot = false) override;
      bool start(bool hotPlug = false) override;
      bool stop() override;
      void stopTransport() override;
      void startTransport() override;
      void seekTransport(int utick) override;
      Transport getState() override { return _state; }
      int sampleRate() const override { return _sampleRate; }
      int bufferSize() override { return 512; }

      void pumpAudio();
      };

} // namespace Ms

#endif
