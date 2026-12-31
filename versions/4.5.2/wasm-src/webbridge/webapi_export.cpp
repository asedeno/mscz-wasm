// SPDX-License-Identifier: GPL-3.0-only
#include <emscripten.h>
#include "webbridge/webapi.h"

using namespace mu::webbridge;

extern "C" {
EMSCRIPTEN_KEEPALIVE void load(const void* source, unsigned int len) { WebApi::instance()->load(source, len); }
EMSCRIPTEN_KEEPALIVE void save() { WebApi::instance()->save(); }
EMSCRIPTEN_KEEPALIVE void startAudioProcessing() { WebApi::instance()->startAudioProcessing(); }
EMSCRIPTEN_KEEPALIVE void reloadSoundFonts() { WebApi::instance()->reloadSoundFonts(); }
EMSCRIPTEN_KEEPALIVE void setTheme(int dark, const char* overridesJson) { WebApi::instance()->setTheme(dark != 0, overridesJson); }
EMSCRIPTEN_KEEPALIVE int loadPalette(const void* source, unsigned int len, const char* filename, int isSite) { return WebApi::instance()->loadPalette(source, len, filename, isSite != 0); }
EMSCRIPTEN_KEEPALIVE int deletePalette(const char* filenameOrName) { return WebApi::instance()->deletePalette(filenameOrName); }
}
