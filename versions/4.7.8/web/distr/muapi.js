// SPDX-License-Identifier: GPL-3.0-only
import MuImpl from "./muimpl.js";

const DEFAULT_SOUNDFONT = "sound/MS%20Basic.sf3";

const MuApi = {
    loadScoreFile: MuImpl.loadScoreFile.bind(MuImpl),
    loadScoreData: MuImpl.loadScoreData.bind(MuImpl),
    saveScoreData: MuImpl.saveScoreData.bind(MuImpl),
    startAudioProcessing: MuImpl.startAudioProcessing.bind(MuImpl),
    setTheme: MuImpl.setTheme.bind(MuImpl),
    loadPalette: MuImpl.loadPalette.bind(MuImpl),
    deletePalette: MuImpl.deletePalette.bind(MuImpl),
    onPaletteChanged: null,
    onPaletteDeleted: null,
};

async function createMuApi(config) {
    if (!config.soundFont) {
        config.soundFont = new URL(DEFAULT_SOUNDFONT, window.location.href).toString();
    }

    MuApi.Module = await MuImpl.loadModule(config);

    MuApi.Module.onProjectSaved = function(data) {
        if (config.onProjectSaved) {
            config.onProjectSaved(data);
        }
    };

    MuApi.Module.onPaletteChanged = function(filename, data) {
        const copy = new Uint8Array(data);
        if (typeof MuApi.onPaletteChanged === 'function') {
            MuApi.onPaletteChanged(filename, copy);
        }
    };

    MuApi.Module.onPaletteDeleted = function(filename) {
        if (typeof MuApi.onPaletteDeleted === 'function') {
            MuApi.onPaletteDeleted(filename);
        }
    };

    return MuApi;
}

export default createMuApi;
