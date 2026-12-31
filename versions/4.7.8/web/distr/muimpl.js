// SPDX-License-Identifier: GPL-3.0-only
import config from "./config.js";
import qtLoad from "./qtloader.js";
import AudioDriver from "./audiodriver.js";

function setupInternalCallbacks(Module) {
    Module.openFileDialog = function(callback) {
        const input = document.createElement('input');
        input.type = 'file';
        input.onchange = (e) => {
            const file = e.target.files && e.target.files[0];
            if (!file) return;
            file.arrayBuffer().then((buf) => callback(file.name, new Uint8Array(buf)));
        };
        input.click();
    };
}

function setupRpc(Module) {
    Module.main_worker_rpcChannel = new MessageChannel();
    Module.main_worker_rpcSend = (data) => Module.main_worker_rpcChannel.port1.postMessage(data);
    Module.main_worker_rpcListen = () => {};
    Module.main_worker_rpcChannel.port1.onmessage = (event) => Module.main_worker_rpcListen(event.data);
}

async function setupDriver(Module) {
    Module.driver = AudioDriver;
    AudioDriver.onInited = function() {
        if (Module.isNeedStartAudio) {
            Module._startAudioProcessing();
        }
        Module.ccall('addSoundFont', '', ['string'], [Module.soundFont]);
    };

    await AudioDriver.setup(Module.config, Module.main_worker_rpcChannel.port2, null, Module.museAudioUrl);
}

const MuImpl = {
    Module: {},

    loadModule: async function(opt) {
        this.Module = {
            config,
            qt: {
                onLoaded: opt.onLoaded,
                onExit: opt.onExit,
                entryFunction: window.MuseScoreStudio_entry,
                containerElements: [opt.screen],
            },
            soundFont: opt.soundFont,
            museAudioUrl: opt.museAudioUrl || './MuseAudio.js',
            locateFile: opt.locateFile || ((path, prefix) => (prefix || '') + path),
            onStartApp: this._onStartApp.bind(this),
        };

        setupRpc(this.Module);
        setupInternalCallbacks(this.Module);
        this.Module = await qtLoad(this.Module);
        return this.Module;
    },

    _onStartApp: async function() {
        await setupDriver(this.Module);
    },

    loadScoreFile: async function(file) {
        if (!file) return;
        this.loadScoreData(new Uint8Array(await file.arrayBuffer()));
    },

    loadScoreData: function(data) {
        const ptr = this.Module._malloc(data.length);
        this.Module.HEAPU8.set(data, ptr);
        this.Module._load(ptr, data.length);
        this.Module._free(ptr);
    },

    saveScoreData: function() {
        this.Module._save();
    },

    startAudioProcessing: async function() {
        if (this.Module.driver && this.Module.driver.inited) {
            this.Module._startAudioProcessing();
        } else {
            this.Module.isNeedStartAudio = true;
        }
    },

    setTheme: function(theme, custom) {
        if (!this.Module || typeof this.Module.ccall !== 'function') return;
        const isDark = theme === true || String(theme || '').toLowerCase() === 'dark';
        const json = (custom && typeof custom === 'object')
            ? JSON.stringify(custom)
            : (typeof custom === 'string' ? custom.trim() : '');
        this.Module.ccall('setTheme', null, ['number', 'string'], [isDark ? 1 : 0, json]);
    },

    loadPalette: function(data, filename = 'custom.mpal', options = {}) {
        if (!this.Module || typeof this.Module.ccall !== 'function') {
            return { ok: false, error: 'loadPalette not available' };
        }
        const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
        const fname = String(filename || 'custom.mpal');
        const isSite = options && options.isSite ? 1 : 0;
        const cells = this.Module.ccall('loadPalette', 'number', ['array', 'number', 'string', 'number'], [bytes, bytes.length, fname, isSite]);
        return cells > 0
            ? { ok: true, cells, filename: fname }
            : { ok: false, error: 'Invalid or empty .mpal palette archive' };
    },

    deletePalette: function(filenameOrName) {
        if (!this.Module || typeof this.Module.ccall !== 'function') return false;
        return this.Module.ccall('deletePalette', 'number', ['string'], [String(filenameOrName || '')]) !== 0;
    },
};

export default MuImpl;
