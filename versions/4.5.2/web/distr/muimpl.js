// SPDX-License-Identifier: GPL-3.0-only
import qtLoad from "./qtloader.js";

function setupInternalCallbacks(Module) {
    Module.openFileDialog = function(callback) {
        const input = document.createElement('input');
        input.type = 'file';
        input.accept = '.mscz,.mscx';
        input.onchange = (e) => {
            const file = e.target.files && e.target.files[0];
            if (!file) return;
            file.arrayBuffer().then((buf) => callback(file.name, new Uint8Array(buf)));
        };
        input.click();
    };
}

const MuImpl = {
    Module: null,
    _pendingSaveResolve: null,

    loadModule: async function(config) {
        const instance = await qtLoad({
            qt: {
                onLoaded: config.onLoaded,
                onExit: config.onExit,
                entryFunction: window.MuseScoreStudio_entry,
                containerElements: [config.screen],
            },
            print: (text) => console.log('[ms45]', text),
            printErr: (text) => console.warn('[ms45-err]', text),
            locateFile: config.locateFile || ((path, prefix) => (prefix || '') + path),
        });

        setupInternalCallbacks(instance);
        this.Module = instance;
        return instance;
    },

    loadScoreFile: async function(file) {
        if (!file) return;
        this.loadScoreData(new Uint8Array(await file.arrayBuffer()));
    },

    loadScoreData: function(data) {
        const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
        const ptr = this.Module._malloc(bytes.length);
        this.Module.HEAPU8.set(bytes, ptr);
        this.Module._load(ptr, bytes.length);
        this.Module._free(ptr);
    },

    saveScoreData: function(timeoutMs = 15000) {
        return new Promise((resolve, reject) => {
            const timer = setTimeout(() => {
                if (this._pendingSaveResolve) {
                    this._pendingSaveResolve = null;
                    reject(new Error('Timed out waiting for saved .mscz bytes'));
                }
            }, timeoutMs);
            this._pendingSaveResolve = (bytes) => {
                clearTimeout(timer);
                resolve(bytes);
            };
            this.Module._save();
        });
    },

    startAudioProcessing: function() {
        if (this.Module && typeof this.Module._startAudioProcessing === 'function') {
            this.Module._startAudioProcessing();
        }
    },

    installSoundFont: function(name, data) {
        if (!this.Module || !this.Module.FS) {
            throw new Error('Emscripten FS not available');
        }
        const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
        this.Module.FS.mkdirTree('/mu/sound');
        this.Module.FS.writeFile('/mu/sound/' + name, bytes);
        this.reloadSoundFonts();
    },

    reloadSoundFonts: function() {
        if (this.Module && typeof this.Module._reloadSoundFonts === 'function') {
            this.Module._reloadSoundFonts();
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
