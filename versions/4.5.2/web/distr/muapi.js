// SPDX-License-Identifier: GPL-3.0-only
import MuImpl from "./muimpl.js";

const MuApi = {
    loadScoreFile: MuImpl.loadScoreFile.bind(MuImpl),
    loadScoreData: MuImpl.loadScoreData.bind(MuImpl),
    saveScoreData: MuImpl.saveScoreData.bind(MuImpl),
    startAudioProcessing: MuImpl.startAudioProcessing.bind(MuImpl),
    installSoundFont: MuImpl.installSoundFont.bind(MuImpl),
    reloadSoundFonts: MuImpl.reloadSoundFonts.bind(MuImpl),
    setTheme: MuImpl.setTheme.bind(MuImpl),
    loadPalette: MuImpl.loadPalette.bind(MuImpl),
    deletePalette: MuImpl.deletePalette.bind(MuImpl),
    onPaletteChanged: null,
    onPaletteDeleted: null,
};

async function createMuApi(config) {
    MuApi.Module = await MuImpl.loadModule(config);
    MuImpl.Module = MuApi.Module;

    MuApi.Module.onProjectSaved = function(data) {
        const copy = new Uint8Array(data);
        if (MuImpl._pendingSaveResolve) {
            const resolve = MuImpl._pendingSaveResolve;
            MuImpl._pendingSaveResolve = null;
            resolve(copy);
        }
        if (config.onProjectSaved) {
            config.onProjectSaved(copy);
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
