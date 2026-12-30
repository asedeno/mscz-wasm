//=============================================================================
//  Clean-room HTML5 Canvas 2D Raster QPA Plugin for Qt 5 (WebAssembly)
//  SPDX-License-Identifier: MIT
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//=============================================================================

#include "qcanvas2d.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDebug>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QMimeData>
#include <QtCore/QtMath>
#include <QtCore/private/qcoreapplication_p.h>

#include <QtGui/QFont>
#include <QtGui/QKeyEvent>
#if QT_CONFIG(draganddrop)
#include <QtGui/private/qsimpledrag_p.h>
#endif
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/private/qguiapplication_p.h>
#include <QtGui/private/qpixmap_raster_p.h>

#include <qpa/qplatforminputcontext.h>
#include <qpa/qplatforminputcontextfactory_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <emscripten.h>

QT_BEGIN_NAMESPACE

extern void qt_scrollRectInImage(QImage &img, const QRect &rect, const QPoint &offset);
extern uint qGlobalPostedEventsCount();

namespace {

constexpr int TITLEBAR_HEIGHT = 26;
constexpr int FRAME_BORDER = 1;
constexpr int SHADOW_OFFSET_X = 3;
constexpr int SHADOW_OFFSET_Y = 4;

enum BrowserEventType {
    EvResize = 1,
    EvMouseDown = 2,
    EvMouseMove = 3,
    EvMouseUp = 4,
    EvWheel = 5,
    EvKeyDown = 6,
    EvKeyUp = 7,
    EvPaste = 8,
    EvHostCommand = 9,
    EvBlur = 10
};

} // namespace

// ---------------------------------------------------------------------------
// JavaScript Canvas 2D + DOM Input Queue Bridge (Zero Wasm Re-entrancy)
// ---------------------------------------------------------------------------

EM_JS(void, qcanvas2d_js_init, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    if (g.__qcanvas2dInited) return;
    g.__qcanvas2dInited = true;
    g.__qcanvas2dQueue = [];
    g.__qcanvas2dWake = null;
    g.__qcanvas2dHostCallback = null;

    if (typeof window === 'undefined' || typeof document === 'undefined') {
        g.__qcanvas2dMetrics = { cssW: 1280, cssH: 800, dpr: 1.0 };
        return;
    }

    function pushEv(ev) {
        window.__qcanvas2dQueue.push(ev);
        if (window.__qcanvas2dWake) {
            const w = window.__qcanvas2dWake;
            window.__qcanvas2dWake = null;
            w();
        }
    }
    window.__qcanvas2dPushEvent = pushEv;

    let canvas = document.getElementById('qtcanvas') || document.querySelector('canvas');
    if (!canvas) {
        canvas = document.createElement('canvas');
        canvas.id = 'qtcanvas';
        canvas.style.cssText = 'display:block;width:100vw;height:100vh;outline:none;';
        document.body.style.margin = '0';
        document.body.style.overflow = 'hidden';
        document.body.appendChild(canvas);
    }
    if (!canvas.hasAttribute('tabindex')) {
        canvas.setAttribute('tabindex', '0');
    }
    window.__qcanvas2dCanvas = canvas;
    window.__qcanvas2dCtx = canvas.getContext('2d', { alpha: false });

    function updateCanvasBacking() {
        const rect = canvas.getBoundingClientRect();
        const rawW = rect.width || window.innerWidth || 1280;
        const rawH = rect.height || window.innerHeight || 800;
        const cssW = Math.max(320, Math.round(rawW));
        const cssH = Math.max(240, Math.round(rawH));
        const rawDpr = window.devicePixelRatio || 1.0;
        // Qt 5.15 QWidget/QBackingStore requires an integer DPR >= 1; fractional or <1
        // browser zoom values clip child widgets and shrink the backing store. Snap up
        // to an integer in [1, 3] and let CSS scale the canvas smoothly.
        const dpr = Math.min(3, Math.max(1, Math.ceil(rawDpr - 1e-3)));
        const physW = Math.round(cssW * dpr);
        const physH = Math.round(cssH * dpr);
        if (canvas.width !== physW || canvas.height !== physH) {
            canvas.width = physW;
            canvas.height = physH;
        }
        return { cssW, cssH, dpr };
    }
    window.__qcanvas2dMetrics = updateCanvasBacking();
    window.__qcanvas2dInternalCopyActive = false;
    window.__qcanvas2dPendingPasteTimer = 0;

    function watchDprMedia() {
        if (typeof window.matchMedia !== 'function') return;
        const dpr = window.devicePixelRatio || 1.0;
        const mq = window.matchMedia(`(resolution: ${dpr}dppx)`);
        const onChange = () => {
            const m = updateCanvasBacking();
            window.__qcanvas2dMetrics = m;
            pushEv({ t: 1, w: m.cssW, h: m.cssH, dpr: m.dpr });
            watchDprMedia();
        };
        if (mq.addEventListener) mq.addEventListener('change', onChange, { once: true });
    }
    watchDprMedia();

    function modsFromEvent(e) {
        let m = 0;
        if (e.shiftKey) m |= 0x02000000;   // Qt::ShiftModifier
        if (e.ctrlKey || e.metaKey) m |= 0x04000000; // Qt::ControlModifier (Cmd on macOS maps to Ctrl in Qt/Linux)
        if (e.altKey) m |= 0x08000000;     // Qt::AltModifier
        return m;
    }

    function qtButton(b) {
        if (b === 0) return 1; // Qt::LeftButton
        if (b === 2) return 2; // Qt::RightButton
        if (b === 1) return 4; // Qt::MiddleButton
        return 0;
    }

    function qtButtonsMask(mask) {
        let r = 0;
        if (mask & 1) r |= 1; // Left
        if (mask & 2) r |= 2; // Right
        if (mask & 4) r |= 4; // Middle
        return r;
    }

    function posFromMouse(e) {
        const rect = canvas.getBoundingClientRect();
        return {
            x: Math.round(e.clientX - rect.left),
            y: Math.round(e.clientY - rect.top)
        };
    }

    window.addEventListener('resize', () => {
        const m = updateCanvasBacking();
        window.__qcanvas2dMetrics = m;
        pushEv({ t: 1, w: m.cssW, h: m.cssH, dpr: m.dpr });
    });
    if (typeof ResizeObserver !== 'undefined') {
        new ResizeObserver(() => {
            const m = updateCanvasBacking();
            if (m.cssW !== window.__qcanvas2dMetrics.cssW ||
                m.cssH !== window.__qcanvas2dMetrics.cssH ||
                m.dpr !== window.__qcanvas2dMetrics.dpr) {
                window.__qcanvas2dMetrics = m;
                pushEv({ t: 1, w: m.cssW, h: m.cssH, dpr: m.dpr });
            }
        }).observe(canvas);
    }

    canvas.addEventListener('contextmenu', (e) => {
        e.preventDefault();
    });

    canvas.addEventListener('mousedown', (e) => {
        canvas.focus();
        const p = posFromMouse(e);
        pushEv({
            t: 2, x: p.x, y: p.y,
            btn: qtButton(e.button),
            btns: qtButtonsMask(e.buttons),
            mods: modsFromEvent(e)
        });
        e.preventDefault();
    });

    window.addEventListener('mousemove', (e) => {
        const p = posFromMouse(e);
        pushEv({
            t: 3, x: p.x, y: p.y,
            btn: 0,
            btns: qtButtonsMask(e.buttons),
            mods: modsFromEvent(e)
        });
    });

    window.addEventListener('mouseup', (e) => {
        const p = posFromMouse(e);
        pushEv({
            t: 4, x: p.x, y: p.y,
            btn: qtButton(e.button),
            btns: qtButtonsMask(e.buttons),
            mods: modsFromEvent(e)
        });
    });

    canvas.addEventListener('wheel', (e) => {
        const p = posFromMouse(e);
        let dx = e.deltaX;
        let dy = e.deltaY;
        if (e.deltaMode === 1) { dx *= 32; dy *= 32; }
        else if (e.deltaMode === 2) { dx *= 240; dy *= 240; }
        pushEv({
            t: 5, x: p.x, y: p.y,
            dx: Math.round(-dx),
            dy: Math.round(-dy),
            btns: qtButtonsMask(e.buttons),
            mods: modsFromEvent(e)
        });
        e.preventDefault();
    }, { passive: false });

    let singleTouchActive = false;
    let multiTouchActive = false;
    let lastTouchPos = { x: 0, y: 0 };

    canvas.addEventListener('touchstart', (e) => {
        if (e.touches.length >= 2) {
            if (singleTouchActive) {
                pushEv({ t: 4, x: lastTouchPos.x, y: lastTouchPos.y, btn: 1, btns: 0, mods: 0 });
                singleTouchActive = false;
            }
            multiTouchActive = true;
            e.preventDefault();
            return;
        }
        if (e.touches.length === 1 && !multiTouchActive) {
            canvas.focus();
            const p = posFromMouse(e.touches[0]);
            lastTouchPos = p;
            singleTouchActive = true;
            pushEv({ t: 2, x: p.x, y: p.y, btn: 1, btns: 1, mods: 0 });
            e.preventDefault();
        }
    }, { passive: false });

    canvas.addEventListener('touchmove', (e) => {
        if (multiTouchActive || e.touches.length !== 1 || !singleTouchActive) return;
        const p = posFromMouse(e.touches[0]);
        lastTouchPos = p;
        pushEv({ t: 3, x: p.x, y: p.y, btn: 0, btns: 1, mods: 0 });
        e.preventDefault();
    }, { passive: false });

    function handleTouchRelease(e) {
        if (singleTouchActive) {
            const touch = (e.changedTouches && e.changedTouches[0]) || null;
            const p = touch ? posFromMouse(touch) : lastTouchPos;
            pushEv({ t: 4, x: p.x, y: p.y, btn: 1, btns: 0, mods: 0 });
            singleTouchActive = false;
            e.preventDefault();
        }
        if (!e.touches || e.touches.length === 0) {
            multiTouchActive = false;
        }
    }
    canvas.addEventListener('touchend', handleTouchRelease, { passive: false });
    canvas.addEventListener('touchcancel', handleTouchRelease, { passive: false });

    window.addEventListener('blur', () => {
        window.__qcanvas2dInternalCopyActive = false;
        pushEv({ t: 10 });
    });

    function shouldAllowBrowserKey(e) {
        // Keep browser DevTools (F12 / Ctrl+Shift+J) and F5 reload, but route Ctrl+R
        // ("Reset shapes and positions") and Ctrl+Shift+I ("Re-pitch note input") to MuseScore.
        if (e.key === 'F12' || e.key === 'F5') return true;
        if ((e.ctrlKey || e.metaKey) && e.shiftKey && (e.key === 'J' || e.key === 'j')) return true;
        return false;
    }

    function isEditableDomTarget(el) {
        if (!el || el === canvas || el === document.body) return false;
        if (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA') return true;
        return Boolean(el.isContentEditable);
    }

    window.addEventListener('keydown', (e) => {
        if (e.defaultPrevented || isEditableDomTarget(document.activeElement)) {
            return;
        }
        if (shouldAllowBrowserKey(e)) return;

        const isCtrlOrCmd = (e.ctrlKey || e.metaKey) && !e.altKey;
        const isCopyOrCut = isCtrlOrCmd && !e.shiftKey &&
            (e.code === 'KeyC' || e.code === 'KeyX' || e.key === 'c' || e.key === 'C' || e.key === 'x' || e.key === 'X');
        if (isCopyOrCut) {
            window.__qcanvas2dInternalCopyActive = true;
        }

        const isPasteShortcut = isCtrlOrCmd && !e.shiftKey &&
            (e.code === 'KeyV' || e.key === 'v' || e.key === 'V');
        if (isPasteShortcut) {
            // Defer Ctrl+V delivery briefly so browser 'paste' event (if fired) can synchronize
            // external OS plain-text clipboard first without double-delivering Ctrl+V.
            if (window.__qcanvas2dPendingPasteTimer) {
                clearTimeout(window.__qcanvas2dPendingPasteTimer);
            }
            const mods = modsFromEvent(e);
            window.__qcanvas2dPendingPasteTimer = setTimeout(() => {
                window.__qcanvas2dPendingPasteTimer = 0;
                pushEv({ t: 6, key: 'v', code: 'KeyV', mods: mods, repeat: 0 });
                pushEv({ t: 7, key: 'v', code: 'KeyV', mods: mods, repeat: 0 });
            }, 50);
            return;
        }

        pushEv({
            t: 6,
            key: e.key || "",
            code: e.code || "",
            mods: modsFromEvent(e),
            repeat: e.repeat ? 1 : 0
        });
        e.preventDefault();
    });

    window.addEventListener('keyup', (e) => {
        if (e.defaultPrevented || isEditableDomTarget(document.activeElement)) {
            return;
        }
        if (shouldAllowBrowserKey(e)) return;
        const isCtrlOrCmd = (e.ctrlKey || e.metaKey) && !e.altKey;
        if (isCtrlOrCmd && (e.code === 'KeyV' || e.key === 'v' || e.key === 'V') && window.__qcanvas2dPendingPasteTimer) {
            return;
        }
        pushEv({
            t: 7,
            key: e.key || "",
            code: e.code || "",
            mods: modsFromEvent(e),
            repeat: 0
        });
        e.preventDefault();
    });

    window.addEventListener('paste', (e) => {
        if (e.defaultPrevented || isEditableDomTarget(document.activeElement)) {
            return;
        }
        if (window.__qcanvas2dPendingPasteTimer) {
            clearTimeout(window.__qcanvas2dPendingPasteTimer);
            window.__qcanvas2dPendingPasteTimer = 0;
        }
        const text = (e.clipboardData && e.clipboardData.getData("text/plain")) || "";
        const allowOverwriteRich = window.__qcanvas2dInternalCopyActive ? 0 : 1;
        if (text) {
            pushEv({ t: 8, text: text, repeat: allowOverwriteRich });
        }
        pushEv({ t: 6, key: 'v', code: 'KeyV', mods: 0x04000000, repeat: 0 });
        pushEv({ t: 7, key: 'v', code: 'KeyV', mods: 0x04000000, repeat: 0 });
        e.preventDefault();
    });
});

EM_JS(int, qcanvas2d_js_get_width, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    return (g.__qcanvas2dMetrics && g.__qcanvas2dMetrics.cssW) || 1280;
});

EM_JS(int, qcanvas2d_js_get_height, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    return (g.__qcanvas2dMetrics && g.__qcanvas2dMetrics.cssH) || 800;
});

EM_JS(double, qcanvas2d_js_get_dpr, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    return (g.__qcanvas2dMetrics && g.__qcanvas2dMetrics.dpr) || 1.0;
});

EM_JS(void, qcanvas2d_js_set_cursor, (const char *cssCursor), {
    if (typeof window !== 'undefined' && window.__qcanvas2dCanvas) {
        window.__qcanvas2dCanvas.style.cursor = UTF8ToString(cssCursor);
    }
});

EM_JS(void, qcanvas2d_js_write_clipboard, (const char *utf8Text), {
    if (typeof navigator !== 'undefined' && navigator.clipboard && navigator.clipboard.writeText) {
        navigator.clipboard.writeText(UTF8ToString(utf8Text)).catch(() => {});
    }
});

EM_JS(void, qcanvas2d_js_set_internal_copy, (int active), {
    if (typeof window !== 'undefined') {
        window.__qcanvas2dInternalCopyActive = (active !== 0);
    }
});

EM_JS(void, qcanvas2d_js_blit, (const uchar *rgbaPtr, int fullW, int fullH, int dx, int dy, int dw, int dh), {
    if (typeof window === 'undefined') return;
    const ctx = window.__qcanvas2dCtx;
    if (!ctx || fullW <= 0 || fullH <= 0 || dw <= 0 || dh <= 0) return;
    const totalBytes = fullW * fullH * 4;
    let clamped;
    if (typeof SharedArrayBuffer !== 'undefined' && HEAPU8.buffer instanceof SharedArrayBuffer) {
        clamped = new Uint8ClampedArray(HEAPU8.slice(rgbaPtr, rgbaPtr + totalBytes).buffer);
    } else {
        clamped = new Uint8ClampedArray(HEAPU8.buffer, rgbaPtr, totalBytes);
    }
    const imgData = new ImageData(clamped, fullW, fullH);
    ctx.putImageData(imgData, 0, 0, dx, dy, dw, dh);
});

EM_JS(int, qcanvas2d_js_queue_len, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    return g.__qcanvas2dQueue ? g.__qcanvas2dQueue.length : 0;
});

// Pop next event and write fields into C++ out-parameters
EM_JS(int, qcanvas2d_js_pop_event, (int *outInts, double *outDpr, char *strBuf1, int strCap1, char *strBuf2, int strCap2), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    if (!g.__qcanvas2dQueue || g.__qcanvas2dQueue.length === 0) return 0;
    const ev = g.__qcanvas2dQueue.shift();
    HEAP32[(outInts >> 2) + 0] = ev.t | 0;
    HEAP32[(outInts >> 2) + 1] = ev.x | 0;
    HEAP32[(outInts >> 2) + 2] = ev.y | 0;
    HEAP32[(outInts >> 2) + 3] = ev.btn | 0;
    HEAP32[(outInts >> 2) + 4] = ev.btns | 0;
    HEAP32[(outInts >> 2) + 5] = ev.mods | 0;
    HEAP32[(outInts >> 2) + 6] = ev.dx | 0;
    HEAP32[(outInts >> 2) + 7] = ev.dy | 0;
    HEAP32[(outInts >> 2) + 8] = ev.w | 0;
    HEAP32[(outInts >> 2) + 9] = ev.h | 0;
    HEAP32[(outInts >> 2) + 10] = ev.repeat | 0;
    HEAPF64[outDpr >> 3] = ev.dpr || 1.0;

    function writeUtf8(str, dst, cap) {
        if (!str || cap <= 1) { HEAPU8[dst] = 0; return; }
        const enc = new TextEncoder().encode(str);
        let n = Math.min(enc.length, cap - 1);
        if (n < enc.length) {
            // Back up to a valid UTF-8 code point boundary
            while (n > 0 && (enc[n] & 0xc0) === 0x80) --n;
        }
        HEAPU8.set(enc.subarray(0, n), dst);
        HEAPU8[dst + n] = 0;
    }
    writeUtf8(ev.key || ev.text || "", strBuf1, strCap1);
    writeUtf8(ev.code || "", strBuf2, strCap2);
    return ev.t | 0;
});

EM_JS(void, qcanvas2d_js_wake, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    if (g.__qcanvas2dWake) {
        const w = g.__qcanvas2dWake;
        g.__qcanvas2dWake = null;
        w();
    }
});

EM_JS(void, qcanvas2d_js_run_host_commands, (), {
    const g = (typeof window !== 'undefined') ? window : globalThis;
    if (g.__qcanvas2dRunHostCommands) {
        g.__qcanvas2dRunHostCommands();
    }
});

EM_JS(int, qcanvas2d_js_wait, (int timeoutMs), {
    if (typeof Asyncify === 'undefined') return 0;
    return Asyncify.handleAsync(async () => {
        const g = (typeof window !== 'undefined') ? window : globalThis;
        if (g.__qcanvas2dQueue && g.__qcanvas2dQueue.length > 0) {
            return 1;
        }
        return await new Promise((resolve) => {
            let timerId = null;
            const done = (val) => {
                if (timerId !== null) {
                    clearTimeout(timerId);
                    timerId = null;
                }
                if (g.__qcanvas2dWake === onWake) {
                    g.__qcanvas2dWake = null;
                }
                resolve(val);
            };
            const onWake = () => done(1);
            g.__qcanvas2dWake = onWake;
            if (timeoutMs >= 0) {
                timerId = setTimeout(() => done(0), timeoutMs);
            }
        });
    });
});

// ---------------------------------------------------------------------------
// Key Mapping Helper
// ---------------------------------------------------------------------------

static quint32 physicalQtKeyFromDomCode(const QString &code)
{
    if (code.startsWith(QLatin1String("Key")) && code.size() == 4) {
        const ushort u = code.at(3).unicode();
        if (u >= 'A' && u <= 'Z')
            return quint32(Qt::Key_A + (u - 'A'));
    }
    if (code.startsWith(QLatin1String("Digit")) && code.size() == 6) {
        const ushort u = code.at(5).unicode();
        if (u >= '0' && u <= '9')
            return quint32(Qt::Key_0 + (u - '0'));
    }
    if (code == QLatin1String("Equal")) return Qt::Key_Equal;
    if (code == QLatin1String("Minus")) return Qt::Key_Minus;
    if (code == QLatin1String("BracketLeft")) return Qt::Key_BracketLeft;
    if (code == QLatin1String("BracketRight")) return Qt::Key_BracketRight;
    if (code == QLatin1String("Comma")) return Qt::Key_Comma;
    if (code == QLatin1String("Period")) return Qt::Key_Period;
    if (code == QLatin1String("Slash")) return Qt::Key_Slash;
    if (code == QLatin1String("Semicolon")) return Qt::Key_Semicolon;
    if (code == QLatin1String("Quote")) return Qt::Key_Apostrophe;
    if (code == QLatin1String("Backslash")) return Qt::Key_Backslash;
    if (code == QLatin1String("Backquote")) return Qt::Key_QuoteLeft;
    return 0;
}

static int mapDomKeyToQt(const QString &key, const QString &code, Qt::KeyboardModifiers mods, QString *outText)
{
    outText->clear();

    if (key == QLatin1String("Enter")) { *outText = QStringLiteral("\r"); return Qt::Key_Return; }
    if (key == QLatin1String("Backspace")) { *outText = QStringLiteral("\b"); return Qt::Key_Backspace; }
    if (key == QLatin1String("Tab")) { *outText = QStringLiteral("\t"); return (mods & Qt::ShiftModifier) ? Qt::Key_Backtab : Qt::Key_Tab; }
    if (key == QLatin1String("Escape")) { return Qt::Key_Escape; }
    if (key == QLatin1String(" ") || key == QLatin1String("Spacebar")) {
        if (!(mods & (Qt::ControlModifier | Qt::AltModifier)))
            *outText = QStringLiteral(" ");
        return Qt::Key_Space;
    }
    if (key == QLatin1String("Delete")) return Qt::Key_Delete;
    if (key == QLatin1String("Insert")) return Qt::Key_Insert;
    if (key == QLatin1String("Home")) return Qt::Key_Home;
    if (key == QLatin1String("End")) return Qt::Key_End;
    if (key == QLatin1String("PageUp")) return Qt::Key_PageUp;
    if (key == QLatin1String("PageDown")) return Qt::Key_PageDown;
    if (key == QLatin1String("ArrowLeft")) return Qt::Key_Left;
    if (key == QLatin1String("ArrowRight")) return Qt::Key_Right;
    if (key == QLatin1String("ArrowUp")) return Qt::Key_Up;
    if (key == QLatin1String("ArrowDown")) return Qt::Key_Down;
    if (key == QLatin1String("Shift")) return Qt::Key_Shift;
    if (key == QLatin1String("Control") || key == QLatin1String("Meta")) return Qt::Key_Control;
    if (key == QLatin1String("Alt")) return Qt::Key_Alt;
    if (key == QLatin1String("CapsLock")) return Qt::Key_CapsLock;

    if (key.startsWith(QLatin1Char('F')) && key.size() >= 2 && key.size() <= 3) {
        bool ok = false;
        int fn = key.mid(1).toInt(&ok);
        if (ok && fn >= 1 && fn <= 24)
            return Qt::Key_F1 + (fn - 1);
    }

    if (key.size() == 1) {
        const QChar ch = key.at(0);
        if (!(mods & (Qt::ControlModifier | Qt::AltModifier)))
            *outText = key;

        const ushort u = ch.unicode();
        if (u >= 'a' && u <= 'z')
            return Qt::Key_A + (u - 'a');
        if (u >= 'A' && u <= 'Z')
            return Qt::Key_A + (u - 'A');
        if (u >= '0' && u <= '9')
            return Qt::Key_0 + (u - '0');
        if (u >= 0x20 && u <= 0x7e)
            return int(u);
        return int(u);
    }

    // Fallback via physical code for modified keys
    if (code.startsWith(QLatin1String("Key")) && code.size() == 4) {
        const ushort u = code.at(3).unicode();
        if (u >= 'A' && u <= 'Z')
            return Qt::Key_A + (u - 'A');
    }
    if (code.startsWith(QLatin1String("Digit")) && code.size() == 6) {
        const ushort u = code.at(5).unicode();
        if (u >= '0' && u <= '9')
            return Qt::Key_0 + (u - '0');
    }

    return Qt::Key_unknown;
}

// ---------------------------------------------------------------------------
// QCanvas2dCursor
// ---------------------------------------------------------------------------

#ifndef QT_NO_CURSOR
void QCanvas2dCursor::changeCursor(QCursor *windowCursor, QWindow *)
{
    const Qt::CursorShape shape = windowCursor ? windowCursor->shape() : Qt::ArrowCursor;
    const char *css = "default";
    switch (shape) {
    case Qt::IBeamCursor: css = "text"; break;
    case Qt::PointingHandCursor: css = "pointer"; break;
    case Qt::WaitCursor: css = "wait"; break;
    case Qt::BusyCursor: css = "progress"; break;
    case Qt::CrossCursor: css = "crosshair"; break;
    case Qt::SizeVerCursor:
    case Qt::SplitVCursor: css = "ns-resize"; break;
    case Qt::SizeHorCursor:
    case Qt::SplitHCursor: css = "ew-resize"; break;
    case Qt::SizeBDiagCursor: css = "nesw-resize"; break;
    case Qt::SizeFDiagCursor: css = "nwse-resize"; break;
    case Qt::SizeAllCursor: css = "move"; break;
    case Qt::OpenHandCursor: css = "grab"; break;
    case Qt::ClosedHandCursor: css = "grabbing"; break;
    case Qt::ForbiddenCursor: css = "not-allowed"; break;
    case Qt::BlankCursor: css = "none"; break;
    default: css = "default"; break;
    }
    qcanvas2d_js_set_cursor(css);
}
#endif

// ---------------------------------------------------------------------------
// QCanvas2dScreen
// ---------------------------------------------------------------------------

static qreal sanitizeDpr(qreal dpr)
{
    if (!(dpr > 0.0))
        return 1.0;
    if (dpr >= 3.0)
        return 3.0;
    return qBound<qreal>(1.0, qreal(qCeil(dpr - 1e-3)), 3.0);
}

QCanvas2dScreen::QCanvas2dScreen(int cssWidth, int cssHeight, qreal dpr)
    : m_geometry(0, 0, cssWidth, cssHeight)
    , m_dpr(sanitizeDpr(dpr))
    , m_cursor(new QCanvas2dCursor)
{
}

void QCanvas2dScreen::updateViewport(int cssWidth, int cssHeight, qreal dpr)
{
    const QRect newGeom(0, 0, cssWidth, cssHeight);
    const qreal newDpr = sanitizeDpr(dpr);
    const bool changed = (newGeom != m_geometry) || !qFuzzyCompare(newDpr, m_dpr);
    m_geometry = newGeom;
    m_dpr = newDpr;
    if (changed) {
        QWindowSystemInterface::handleScreenGeometryChange(screen(), m_geometry, m_geometry);
    }
}

QPixmap QCanvas2dScreen::grabWindow(WId, int, int, int, int) const
{
    return QPixmap();
}

// ---------------------------------------------------------------------------
// QCanvas2dClipboard
// ---------------------------------------------------------------------------

QCanvas2dClipboard::~QCanvas2dClipboard()
{
    delete m_data;
}

QMimeData *QCanvas2dClipboard::mimeData(QClipboard::Mode mode)
{
    if (mode != QClipboard::Clipboard)
        return nullptr;
    if (!m_data)
        m_data = new QMimeData();
    return m_data;
}

void QCanvas2dClipboard::setMimeData(QMimeData *data, QClipboard::Mode mode)
{
    if (mode != QClipboard::Clipboard)
        return;
    if (m_data == data)
        return;
    delete m_data;
    m_data = data;
    m_ownsRichInternal = (m_data && !m_data->hasText() && !m_data->formats().isEmpty());
    qcanvas2d_js_set_internal_copy(m_ownsRichInternal ? 1 : 0);
    if (m_data && m_data->hasText()) {
        const QByteArray utf8 = m_data->text().toUtf8();
        qcanvas2d_js_write_clipboard(utf8.constData());
    }
    emitChanged(QClipboard::Clipboard);
}

bool QCanvas2dClipboard::supportsMode(QClipboard::Mode mode) const
{
    return mode == QClipboard::Clipboard;
}

bool QCanvas2dClipboard::ownsMode(QClipboard::Mode mode) const
{
    return mode == QClipboard::Clipboard && m_data != nullptr;
}

void QCanvas2dClipboard::setBrowserPlainText(const QString &text, bool allowOverwriteRich)
{
    if (m_ownsRichInternal && !allowOverwriteRich)
        return;
    auto *mime = new QMimeData();
    mime->setText(text);
    delete m_data;
    m_data = mime;
    m_ownsRichInternal = false;
    emitChanged(QClipboard::Clipboard);
}

// ---------------------------------------------------------------------------
// QCanvas2dFontDatabase
// ---------------------------------------------------------------------------

void QCanvas2dFontDatabase::populateFontDatabase()
{
    static const char *const builtinCandidates[] = {
        ":/fonts/FreeSans.ttf",
        ":/fonts/FreeSerif.ttf",
        "/usr/share/mscore-3.6/fonts/FreeSans.ttf",
        "/usr/share/mscore-3.6/fonts/FreeSerif.ttf",
        "/fonts/FreeSans.ttf",
    };
    for (const char *path : builtinCandidates) {
        QFile f(QString::fromLatin1(path));
        if (f.exists() && f.open(QIODevice::ReadOnly)) {
            addTTFile(f.readAll(), QByteArray(path));
        }
    }

    // Standard desktop/Finale/MusicXML font family substitutions
    QFont::insertSubstitutions(QStringLiteral("Times New Roman"),
                               { QStringLiteral("FreeSerif"), QStringLiteral("Edwin") });
    QFont::insertSubstitutions(QStringLiteral("Times"),
                               { QStringLiteral("FreeSerif"), QStringLiteral("Edwin") });
    QFont::insertSubstitutions(QStringLiteral("Georgia"),
                               { QStringLiteral("Edwin"), QStringLiteral("FreeSerif") });
    QFont::insertSubstitutions(QStringLiteral("Garamond"),
                               { QStringLiteral("Edwin"), QStringLiteral("FreeSerif") });
    QFont::insertSubstitutions(QStringLiteral("Century Schoolbook"),
                               { QStringLiteral("Edwin"), QStringLiteral("FreeSerif") });
    QFont::insertSubstitutions(QStringLiteral("JazzText"),
                               { QStringLiteral("MuseJazz Text"), QStringLiteral("Petaluma Script") });
    QFont::insertSubstitutions(QStringLiteral("Broadway Copyist Text"),
                               { QStringLiteral("MuseJazz Text"), QStringLiteral("Petaluma Text") });
    QFont::insertSubstitutions(QStringLiteral("Arial"),
                               { QStringLiteral("FreeSans") });
    QFont::insertSubstitutions(QStringLiteral("Helvetica"),
                               { QStringLiteral("FreeSans") });
    QFont::insertSubstitutions(QStringLiteral("Verdana"),
                               { QStringLiteral("FreeSans") });
    QFont::insertSubstitutions(QStringLiteral("Calibri"),
                               { QStringLiteral("FreeSans") });
}

QFont QCanvas2dFontDatabase::defaultFont() const
{
    return QFont(QStringLiteral("FreeSans"), 10);
}

QStringList QCanvas2dFontDatabase::fallbacksForFamily(const QString &family, QFont::Style style,
                                                      QFont::StyleHint styleHint, QChar::Script script) const
{
    Q_UNUSED(style);
    Q_UNUSED(script);
    QStringList fb;
    const QString lower = family.toLower();
    if (lower.contains(QLatin1String("jazz")) || lower.contains(QLatin1String("broadway"))
        || lower.contains(QLatin1String("ash")) || lower.contains(QLatin1String("petaluma"))) {
        fb << QStringLiteral("MuseJazz Text")
           << QStringLiteral("Petaluma Text");
    }
    if (styleHint == QFont::Serif || lower.contains(QLatin1String("serif"))
        || lower.contains(QLatin1String("times")) || lower.contains(QLatin1String("roman"))
        || lower.contains(QLatin1String("edwin")) || lower.contains(QLatin1String("georgia"))) {
        fb << QStringLiteral("FreeSerif")
           << QStringLiteral("Edwin")
           << QStringLiteral("FreeSans");
    } else {
        fb << QStringLiteral("FreeSans")
           << QStringLiteral("FreeSerif")
           << QStringLiteral("Edwin");
    }
    fb << QStringLiteral("MScore Text")
       << QStringLiteral("Leland Text")
       << QStringLiteral("Bravura Text");
    fb.removeAll(family);
    return fb;
}

// ---------------------------------------------------------------------------
// QCanvas2dWindow
// ---------------------------------------------------------------------------

QCanvas2dWindow::QCanvas2dWindow(QWindow *window)
    : QPlatformWindow(window)
{
    static WId s_nextId = 1;
    m_winId = s_nextId++;
    m_title = window->title();

    auto *integ = QCanvas2dIntegration::instance();
    updateDecorationPolicy();

    const QRect screenRect = screen()->geometry();
    QRect initial = window->geometry();

    if (m_isMain) {
        initial = screenRect;
    } else {
        if (initial.width() <= 0) initial.setWidth(480);
        if (initial.height() <= 0) initial.setHeight(320);
        const Qt::WindowType wt = window->type();
        if ((wt == Qt::Dialog || wt == Qt::Tool) && initial.topLeft() == QPoint(0, 0)) {
            initial.moveCenter(screenRect.center());
        }
        // Keep popups and dialogs on screen
        if (initial.right() > screenRect.right())
            initial.moveRight(screenRect.right());
        if (initial.bottom() > screenRect.bottom())
            initial.moveBottom(screenRect.bottom());
        if (initial.left() < m_margins.left())
            initial.moveLeft(m_margins.left());
        if (initial.top() < m_margins.top())
            initial.moveTop(m_margins.top());
    }

    m_normalGeometry = initial;
    applyGeometry(initial);
    integ->registerWindow(this);
}

QCanvas2dWindow::~QCanvas2dWindow()
{
    if (auto *integ = QCanvas2dIntegration::instance())
        integ->unregisterWindow(this);
}

void QCanvas2dWindow::updateDecorationPolicy()
{
    const Qt::WindowFlags flags = window()->flags();
    const Qt::WindowType wt = window()->type();
    const bool isPopupOrTip = (wt == Qt::Popup || wt == Qt::ToolTip || wt == Qt::SplashScreen);
    const bool frameless = (flags & Qt::FramelessWindowHint) || isPopupOrTip;

    // The first standard top-level window without a transient parent fills the viewport
    m_isMain = false;
    if (!isPopupOrTip && wt == Qt::Window && window()->transientParent() == nullptr && parent() == nullptr) {
        bool hasMainAlready = false;
        for (QCanvas2dWindow *other : QCanvas2dIntegration::instance()->windowStack()) {
            if (other != this && other->isPrimaryMainWindow()) {
                hasMainAlready = true;
                break;
            }
        }
        if (!hasMainAlready)
            m_isMain = true;
    }

    m_decorated = !m_isMain && !frameless && (wt == Qt::Dialog || wt == Qt::Tool || wt == Qt::Window);
    if (m_decorated)
        m_margins = QMargins(FRAME_BORDER, TITLEBAR_HEIGHT, FRAME_BORDER, FRAME_BORDER);
    else
        m_margins = QMargins(0, 0, 0, 0);
}

QRect QCanvas2dWindow::outerGeometry() const
{
    const QRect g = geometry();
    return g.adjusted(-m_margins.left(), -m_margins.top(), m_margins.right(), m_margins.bottom());
}

QRect QCanvas2dWindow::paintedGeometry() const
{
    const QRect outer = outerGeometry();
    return m_decorated ? outer.united(outer.translated(SHADOW_OFFSET_X, SHADOW_OFFSET_Y)) : outer;
}

QRect QCanvas2dWindow::titleBarRect() const
{
    if (!m_decorated)
        return QRect();
    const QRect outer = outerGeometry();
    return QRect(outer.left(), outer.top(), outer.width(), TITLEBAR_HEIGHT);
}

QRect QCanvas2dWindow::closeButtonRect() const
{
    if (!m_decorated)
        return QRect();
    const QRect tb = titleBarRect();
    return QRect(tb.right() - 24, tb.top() + 3, 20, 20);
}

void QCanvas2dWindow::setGeometry(const QRect &rect)
{
    QRect target = rect;
    if (m_isMain) {
        target = screen()->geometry();
    } else {
        const QRect sr = screen()->geometry();
        if (target.width() <= 0) target.setWidth(1);
        if (target.height() <= 0) target.setHeight(1);
        const Qt::WindowType wt = window()->type();
        if (wt == Qt::Popup || wt == Qt::ToolTip) {
            if (target.right() > sr.right()) target.moveRight(sr.right());
            if (target.bottom() > sr.bottom()) target.moveBottom(sr.bottom());
        }
        if (target.left() < m_margins.left()) target.moveLeft(m_margins.left());
        if (target.top() < m_margins.top()) target.moveTop(m_margins.top());
    }
    m_normalGeometry = target;
    applyGeometry(target);
}

void QCanvas2dWindow::applyGeometry(const QRect &rect)
{
    const QRect oldPainted = paintedGeometry();
    QPlatformWindow::setGeometry(rect);
    if (m_visible) {
        QWindowSystemInterface::handleGeometryChange(window(), rect);
        QWindowSystemInterface::handleExposeEvent(window(), QRect(QPoint(0, 0), rect.size()));
        if (auto *integ = QCanvas2dIntegration::instance()) {
            integ->markDirty(oldPainted);
            integ->markDirty(paintedGeometry());
        }
    }
}

void QCanvas2dWindow::syncToScreenResize(const QRect &screenRect)
{
    if (m_backingStore)
        m_backingStore->ensureDevicePixelRatio();
    if (m_isMain || (m_windowState & (Qt::WindowMaximized | Qt::WindowFullScreen))) {
        applyGeometry(screenRect);
    } else if (m_visible) {
        QWindowSystemInterface::handleExposeEvent(window(), QRect(QPoint(0, 0), geometry().size()));
    }
}

void QCanvas2dWindow::moveOuterBy(const QPoint &delta)
{
    if (m_isMain || delta.isNull())
        return;
    const QRect sr = screen()->geometry();
    QRect next = geometry().translated(delta);
    if (next.left() < m_margins.left()) next.moveLeft(m_margins.left());
    if (next.top() < m_margins.top()) next.moveTop(m_margins.top());
    if (next.left() > sr.right() - 48) next.moveLeft(sr.right() - 48);
    if (next.top() > sr.bottom() - 24) next.moveTop(sr.bottom() - 24);
    m_normalGeometry = next;
    applyGeometry(next);
}

void QCanvas2dWindow::setWindowState(Qt::WindowStates state)
{
    m_windowState = state;
    if (state & (Qt::WindowMaximized | Qt::WindowFullScreen)) {
        m_decorated = false;
        m_margins = QMargins(0, 0, 0, 0);
        applyGeometry(screen()->geometry());
    } else if (!m_isMain) {
        updateDecorationPolicy();
        applyGeometry(m_normalGeometry);
    }
    QWindowSystemInterface::handleWindowStateChanged(window(), state);
}

void QCanvas2dWindow::setVisible(bool visible)
{
    if (m_visible == visible)
        return;
    m_visible = visible;
    auto *integ = QCanvas2dIntegration::instance();

    if (visible) {
        updateDecorationPolicy();
        QRect g = m_isMain ? screen()->geometry() : geometry();
        if (!m_isMain && (window()->type() == Qt::Dialog || window()->type() == Qt::Tool)) {
            if (g.topLeft() == QPoint(m_margins.left(), m_margins.top()) || g.topLeft() == QPoint(0, 0)) {
                g.moveCenter(screen()->geometry().center());
                if (g.top() < m_margins.top()) g.moveTop(m_margins.top());
            }
        }
        QPlatformWindow::setGeometry(g);
        integ->raiseWindow(this);
        QWindowSystemInterface::handleGeometryChange(window(), g);
        if (window()->type() != Qt::ToolTip && window()->type() != Qt::Popup)
            QWindowSystemInterface::handleWindowActivated(window());
        QWindowSystemInterface::handleExposeEvent(window(), QRect(QPoint(0, 0), g.size()));
        integ->markDirty(paintedGeometry());
    } else {
        integ->markDirty(paintedGeometry());
        QWindowSystemInterface::handleExposeEvent(window(), QRegion());
        // Re-activate topmost remaining focusable window
        const auto &stack = integ->windowStack();
        for (int i = stack.size() - 1; i >= 0; --i) {
            QCanvas2dWindow *cand = stack.at(i);
            if (cand != this && cand->isVisible() && cand->window()->type() != Qt::ToolTip && cand->window()->type() != Qt::Popup) {
                QWindowSystemInterface::handleWindowActivated(cand->window());
                if (cand->hasDecoration())
                    integ->markDirty(cand->titleBarRect());
                break;
            }
        }
    }
}

void QCanvas2dWindow::requestActivateWindow()
{
    if (m_visible && window()->type() != Qt::ToolTip && window()->type() != Qt::Popup) {
        QCanvas2dIntegration::instance()->raiseWindow(this);
        QWindowSystemInterface::handleWindowActivated(window());
    }
}

void QCanvas2dWindow::raise()
{
    QCanvas2dIntegration::instance()->raiseWindow(this);
}

void QCanvas2dWindow::lower()
{
    QCanvas2dIntegration::instance()->lowerWindow(this);
}

void QCanvas2dWindow::setWindowTitle(const QString &title)
{
    m_title = title;
    if (m_visible && m_decorated)
        QCanvas2dIntegration::instance()->markDirty(titleBarRect());
}

qreal QCanvas2dWindow::devicePixelRatio() const
{
    return screen() ? screen()->devicePixelRatio() : 1.0;
}

void QCanvas2dWindow::propagateSizeHints()
{
}

// ---------------------------------------------------------------------------
// QCanvas2dBackingStore
// ---------------------------------------------------------------------------

QCanvas2dBackingStore::QCanvas2dBackingStore(QWindow *window)
    : QPlatformBackingStore(window)
{
    if (window && window->handle())
        static_cast<QCanvas2dWindow *>(window->handle())->setBackingStore(this);
}

QCanvas2dBackingStore::~QCanvas2dBackingStore()
{
    if (window() && window()->handle()) {
        auto *cw = static_cast<QCanvas2dWindow *>(window()->handle());
        if (cw->backingStore() == this)
            cw->setBackingStore(nullptr);
    }
}

void QCanvas2dBackingStore::resize(const QSize &size, const QRegion &)
{
    if (window() && window()->handle())
        static_cast<QCanvas2dWindow *>(window()->handle())->setBackingStore(this);

    m_logicalSize = size;
    const qreal dpr = window() ? window()->devicePixelRatio() : 1.0;
    const QSize physSize(qMax(1, qRound(size.width() * dpr)),
                         qMax(1, qRound(size.height() * dpr)));

    if (m_image.size() != physSize || !qFuzzyCompare(m_image.devicePixelRatio(), dpr)) {
        m_image = QImage(physSize, QImage::Format_RGBA8888_Premultiplied);
        m_image.setDevicePixelRatio(dpr);
        m_image.fill(Qt::transparent);
    }
}

void QCanvas2dBackingStore::ensureDevicePixelRatio()
{
    if (!m_logicalSize.isEmpty())
        resize(m_logicalSize, QRegion());
}

void QCanvas2dBackingStore::flush(QWindow *win, const QRegion &region, const QPoint &offset)
{
    QWindow *tlw = this->window();
    if (!tlw || !tlw->handle())
        return;
    auto *cw = static_cast<QCanvas2dWindow *>(tlw->handle());
    cw->setBackingStore(this);

    // Without AA_EnableHighDpiScaling, QBackingStore::flush passes logical
    // (device-independent) coordinates — the same coordinate space as resize().
    QRect logicalLocal = region.boundingRect().translated(offset);
    Q_UNUSED(win);
    QCanvas2dIntegration::instance()->markDirty(logicalLocal.translated(cw->geometry().topLeft()));
}

bool QCanvas2dBackingStore::scroll(const QRegion &area, int dx, int dy)
{
    if (m_image.isNull())
        return false;
    // Only use fast pixel-blt scrolling at 1.0 DPR; fractional/HiDPI DPRs
    // fall back to clean repaint to avoid subpixel/coordinate mismatch.
    if (!qFuzzyCompare(m_image.devicePixelRatio(), 1.0))
        return false;
    for (const QRect &rect : area)
        qt_scrollRectInImage(m_image, rect, QPoint(dx, dy));
    return true;
}

// ---------------------------------------------------------------------------
// QCanvas2dEventDispatcher
// ---------------------------------------------------------------------------

QCanvas2dEventDispatcher::QCanvas2dEventDispatcher(QObject *parent)
    : QAbstractEventDispatcher(parent)
{
}

bool QCanvas2dEventDispatcher::processEvents(QEventLoop::ProcessEventsFlags flags)
{
    m_interrupted = false;
    emit awake();

    auto *integ = QCanvas2dIntegration::instance();
    bool didWork = false;

    qcanvas2d_js_run_host_commands();

    if (!(flags & QEventLoop::ExcludeUserInputEvents)) {
        if (integ->drainBrowserEvents())
            didWork = true;
    }

    if (QWindowSystemInterface::sendWindowSystemEvents(flags))
        didWork = true;

    QCoreApplication::sendPostedEvents();

    if (!(flags & QEventLoop::X11ExcludeTimers)) {
        if (m_timerList.activateTimers() > 0)
            didWork = true;
    }

    QCoreApplication::sendPostedEvents();
    if (QWindowSystemInterface::sendWindowSystemEvents(flags))
        didWork = true;

    integ->compositeAndBlitIfDirty();

    const bool canWait = (flags & QEventLoop::WaitForMoreEvents)
        && !m_interrupted
        && !didWork
        && !QWindowSystemInterface::windowSystemEventsQueued()
        && qcanvas2d_js_queue_len() == 0;

    if (canWait) {
        emit aboutToBlock();
        timespec ts = { 0, 0 };
        int waitMs = -1;
        if (m_timerList.timerWait(ts)) {
            waitMs = int(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
            if (waitMs < 0)
                waitMs = 0;
        }
        qcanvas2d_js_wait(waitMs);

        qcanvas2d_js_run_host_commands();
        if (!(flags & QEventLoop::ExcludeUserInputEvents)) {
            if (integ->drainBrowserEvents())
                didWork = true;
        }
        if (QWindowSystemInterface::sendWindowSystemEvents(flags))
            didWork = true;
        if (!(flags & QEventLoop::X11ExcludeTimers)) {
            if (m_timerList.activateTimers() > 0)
                didWork = true;
        }
        QCoreApplication::sendPostedEvents();
        if (QWindowSystemInterface::sendWindowSystemEvents(flags))
            didWork = true;
        integ->compositeAndBlitIfDirty();
    }

    return didWork;
}

bool QCanvas2dEventDispatcher::hasPendingEvents()
{
    return qGlobalPostedEventsCount() > 0
        || QWindowSystemInterface::windowSystemEventsQueued()
        || qcanvas2d_js_queue_len() > 0;
}

void QCanvas2dEventDispatcher::registerSocketNotifier(QSocketNotifier *) {}
void QCanvas2dEventDispatcher::unregisterSocketNotifier(QSocketNotifier *) {}

void QCanvas2dEventDispatcher::registerTimer(int timerId, int interval, Qt::TimerType timerType, QObject *object)
{
    m_timerList.registerTimer(timerId, interval, timerType, object);
}

bool QCanvas2dEventDispatcher::unregisterTimer(int timerId)
{
    return m_timerList.unregisterTimer(timerId);
}

bool QCanvas2dEventDispatcher::unregisterTimers(QObject *object)
{
    return m_timerList.unregisterTimers(object);
}

QList<QAbstractEventDispatcher::TimerInfo> QCanvas2dEventDispatcher::registeredTimers(QObject *object) const
{
    return m_timerList.registeredTimers(object);
}

int QCanvas2dEventDispatcher::remainingTime(int timerId)
{
    return m_timerList.timerRemainingTime(timerId);
}

void QCanvas2dEventDispatcher::wakeUp()
{
    qcanvas2d_js_wake();
}

void QCanvas2dEventDispatcher::interrupt()
{
    m_interrupted = true;
    qcanvas2d_js_wake();
}

void QCanvas2dEventDispatcher::flush()
{
    if (auto *integ = QCanvas2dIntegration::instance())
        integ->compositeAndBlitIfDirty();
}

// ---------------------------------------------------------------------------
// QCanvas2dTheme
// ---------------------------------------------------------------------------

namespace {

class QCanvas2dTheme : public QPlatformTheme
{
public:
    QVariant themeHint(ThemeHint hint) const override
    {
        switch (hint) {
        case StyleNames:
            return QVariant(QStringList(QStringLiteral("fusion")));
        case MouseDoubleClickInterval:
            return 400;
        default:
            break;
        }
        return QPlatformTheme::themeHint(hint);
    }

    const QFont *font(Font type = SystemFont) const override
    {
        Q_UNUSED(type);
        static const QFont sysFont(QStringLiteral("FreeSans"), 10);
        return &sysFont;
    }
};

} // namespace

// ---------------------------------------------------------------------------
// QCanvas2dIntegration
// ---------------------------------------------------------------------------

QCanvas2dIntegration *QCanvas2dIntegration::s_instance = nullptr;

QCanvas2dIntegration::QCanvas2dIntegration()
    : m_fontDatabase(new QCanvas2dFontDatabase)
    , m_clipboard(new QCanvas2dClipboard)
#if QT_CONFIG(draganddrop)
    , m_drag(new QSimpleDrag)
#endif
    , m_services(new QPlatformServices)
    , m_nativeInterface(new QPlatformNativeInterface)
{
    s_instance = this;
    qcanvas2d_js_init();

    const int w = qcanvas2d_js_get_width();
    const int h = qcanvas2d_js_get_height();
    const qreal dpr = qcanvas2d_js_get_dpr();

    m_screen = new QCanvas2dScreen(w, h, dpr);
    QWindowSystemInterface::handleScreenAdded(m_screen);
}

QCanvas2dIntegration::~QCanvas2dIntegration()
{
    if (s_instance == this)
        s_instance = nullptr;
}

void QCanvas2dIntegration::initialize()
{
    m_inputContext.reset(QPlatformInputContextFactory::create());
}

bool QCanvas2dIntegration::hasCapability(Capability cap) const
{
    switch (cap) {
    case ThreadedPixmaps:
    case MultipleWindows:
    case NonFullScreenWindows:
        return true;
    default:
        return QPlatformIntegration::hasCapability(cap);
    }
}

QPlatformWindow *QCanvas2dIntegration::createPlatformWindow(QWindow *window) const
{
    return new QCanvas2dWindow(window);
}

QPlatformBackingStore *QCanvas2dIntegration::createPlatformBackingStore(QWindow *window) const
{
    return new QCanvas2dBackingStore(window);
}

QAbstractEventDispatcher *QCanvas2dIntegration::createEventDispatcher() const
{
    return new QCanvas2dEventDispatcher();
}

QStringList QCanvas2dIntegration::themeNames() const
{
    return QStringList(QStringLiteral("canvas2d"));
}

QPlatformTheme *QCanvas2dIntegration::createPlatformTheme(const QString &name) const
{
    if (name == QLatin1String("canvas2d"))
        return new QCanvas2dTheme();
    return nullptr;
}

QList<int> QCanvas2dIntegration::possibleKeys(const QKeyEvent *event) const
{
    QList<int> keys;
    if (!event)
        return keys;

    const int key = event->key();
    const int mods = int(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
    if (key != 0 && key != Qt::Key_unknown)
        keys.append(key | mods);

    // Shifted non-alphabetic ASCII symbols (e.g. '+', '<', '>', '{', '}', ':', '(', 'Ctrl++', 'Alt++')
    // are specified in Qt QKeySequence without ShiftModifier because Shift produced the symbol itself.
    if ((mods & Qt::ShiftModifier) && key >= 0x21 && key <= 0x7e && !(key >= Qt::Key_A && key <= Qt::Key_Z)) {
        const int unshiftedSym = key | (mods & ~int(Qt::ShiftModifier));
        if (!keys.contains(unshiftedSym))
            keys.append(unshiftedSym);
    }

    // Allow Ctrl+= (US/UK keyboards without holding Shift) to match Ctrl++ (Zoom In)
    if ((mods & Qt::ControlModifier) && key == Qt::Key_Equal) {
        const int ctrlPlus = int(Qt::Key_Plus) | (mods & ~int(Qt::ShiftModifier));
        if (!keys.contains(ctrlPlus))
            keys.append(ctrlPlus);
    }

    // Also offer physical key code + modifiers (fixes Shift+0..9 TAB, macOS Option+1..9 intervals,
    // and Ctrl/Alt shortcuts on non-Latin keyboard layouts).
    const int physKey = int(event->nativeVirtualKey());
    if (physKey != 0 && physKey != Qt::Key_unknown) {
        const int physCombo = physKey | mods;
        if (!keys.contains(physCombo))
            keys.append(physCombo);
    }

    return keys;
}

void QCanvas2dIntegration::registerWindow(QCanvas2dWindow *win)
{
    if (!m_windows.contains(win))
        m_windows.append(win);
}

void QCanvas2dIntegration::unregisterWindow(QCanvas2dWindow *win)
{
    if (m_draggingWindow == win)
        m_draggingWindow = nullptr;
    if (m_mouseGrabWindow == win)
        m_mouseGrabWindow = nullptr;
    if (m_hoverWindow == win->window())
        m_hoverWindow = nullptr;
    m_windows.removeAll(win);
    markAllDirty();
}

void QCanvas2dIntegration::raiseWindow(QCanvas2dWindow *win)
{
    if (!win)
        return;
    for (QCanvas2dWindow *other : m_windows) {
        if (other != win && other->isVisible() && other->hasDecoration())
            markDirty(other->titleBarRect());
    }
    m_windows.removeAll(win);
    if (win->isPrimaryMainWindow()) {
        m_windows.prepend(win);
    } else {
        m_windows.append(win);
    }
    markDirty(win->paintedGeometry());
}

void QCanvas2dIntegration::lowerWindow(QCanvas2dWindow *win)
{
    if (!win)
        return;
    m_windows.removeAll(win);
    m_windows.prepend(win);
    markDirty(win->paintedGeometry());
}

void QCanvas2dIntegration::markDirty(const QRect &logicalRect)
{
    if (logicalRect.isEmpty())
        return;
    if (m_dirtyLogical.isEmpty())
        m_dirtyLogical = logicalRect;
    else
        m_dirtyLogical = m_dirtyLogical.united(logicalRect);
}

void QCanvas2dIntegration::markAllDirty()
{
    m_allDirty = true;
}

void QCanvas2dIntegration::compositeAndBlitIfDirty()
{
    if (!m_screen)
        return;
    const QRect screenLogical = m_screen->geometry();
    const qreal dpr = m_screen->devicePixelRatio();
    const QSize physSize(qMax(1, qRound(screenLogical.width() * dpr)),
                         qMax(1, qRound(screenLogical.height() * dpr)));

    if (m_composite.size() != physSize || !qFuzzyCompare(m_composite.devicePixelRatio(), dpr)) {
        m_composite = QImage(physSize, QImage::Format_RGBA8888_Premultiplied);
        m_composite.setDevicePixelRatio(dpr);
        m_allDirty = true;
    }

    QRect dirtyLog = m_allDirty ? screenLogical : m_dirtyLogical.intersected(screenLogical);
    m_dirtyLogical = QRect();
    m_allDirty = false;

    if (dirtyLog.isEmpty())
        return;

    // Expand slightly for subpixel / anti-alias / shadow edges
    dirtyLog = dirtyLog.adjusted(-2, -2, 2, 2).intersected(screenLogical);

    QPainter p(&m_composite);
    p.setClipRect(dirtyLog);
    p.fillRect(dirtyLog, QColor(0x2c, 0x2c, 0x30));

    QWindow *activeWin = QGuiApplication::focusWindow();

    for (QCanvas2dWindow *cw : m_windows) {
        if (!cw->isVisible())
            continue;
        const QRect outer = cw->outerGeometry();
        if (!cw->paintedGeometry().adjusted(-2, -2, 2, 2).intersects(dirtyLog))
            continue;

        if (cw->hasDecoration()) {
            // Subtle drop shadow + title bar + border
            p.fillRect(outer.translated(SHADOW_OFFSET_X, SHADOW_OFFSET_Y), QColor(0, 0, 0, 80));
            const bool isActive = (cw->window() == activeWin);
            const QRect tb = cw->titleBarRect();
            p.fillRect(tb, isActive ? QColor(0x3e, 0x44, 0x52) : QColor(0x33, 0x35, 0x3b));
            p.setPen(QColor(0xe6, 0xe8, 0xee));
            QFont titleFont(QStringLiteral("FreeSans"), 9, QFont::Bold);
            p.setFont(titleFont);
            const QString titleText = cw->title().isEmpty() ? QCoreApplication::applicationName() : cw->title();
            p.drawText(tb.adjusted(10, 0, -30, 0), Qt::AlignVCenter | Qt::AlignLeft, titleText);

            // Close button [x]
            const QRect cb = cw->closeButtonRect();
            p.setPen(QPen(QColor(0xd8, 0xdc, 0xe4), 1.6));
            const QPoint c = cb.center();
            p.drawLine(c.x() - 4, c.y() - 4, c.x() + 4, c.y() + 4);
            p.drawLine(c.x() + 4, c.y() - 4, c.x() - 4, c.y() + 4);

            p.fillRect(cw->geometry(), QColor(0xf4, 0xf4, 0xf4));
        }

        if (QCanvas2dBackingStore *store = cw->backingStore()) {
            const QImage &img = store->image();
            if (!img.isNull())
                p.drawImage(cw->geometry().topLeft(), img);
        }

        if (cw->hasDecoration() || cw->window()->type() == Qt::Popup || cw->window()->type() == Qt::ToolTip) {
            p.setPen(QColor(0x5a, 0x5e, 0x68));
            p.setBrush(Qt::NoBrush);
            p.drawRect(outer.adjusted(0, 0, -1, -1));
        }
    }
    p.end();

    const int dx = qMax(0, qFloor(dirtyLog.left() * dpr));
    const int dy = qMax(0, qFloor(dirtyLog.top() * dpr));
    const int right = qMin(physSize.width(), qCeil((dirtyLog.left() + dirtyLog.width()) * dpr));
    const int bottom = qMin(physSize.height(), qCeil((dirtyLog.top() + dirtyLog.height()) * dpr));
    const int dw = right - dx;
    const int dh = bottom - dy;
    if (dw > 0 && dh > 0) {
        qcanvas2d_js_blit(m_composite.constBits(), physSize.width(), physSize.height(), dx, dy, dw, dh);
    }
}

QCanvas2dWindow *QCanvas2dIntegration::topmostPopupWindow() const
{
    for (int i = m_windows.size() - 1; i >= 0; --i) {
        QCanvas2dWindow *w = m_windows.at(i);
        if (w->isVisible() && w->window()->type() == Qt::Popup)
            return w;
    }
    return nullptr;
}

QCanvas2dWindow *QCanvas2dIntegration::activeModalWindow() const
{
    QWindow *mw = QGuiApplication::modalWindow();
    if (mw && mw->handle()) {
        auto *cw = static_cast<QCanvas2dWindow *>(mw->handle());
        if (cw->isVisible())
            return cw;
    }
    return nullptr;
}

QCanvas2dWindow *QCanvas2dIntegration::windowAtPoint(const QPoint &globalPos, bool *inTitleBar, bool *inCloseBtn) const
{
    if (inTitleBar) *inTitleBar = false;
    if (inCloseBtn) *inCloseBtn = false;

    for (int i = m_windows.size() - 1; i >= 0; --i) {
        QCanvas2dWindow *w = m_windows.at(i);
        if (!w->isVisible() || w->window()->type() == Qt::ToolTip)
            continue;
        if (w->outerGeometry().contains(globalPos)) {
            if (w->hasDecoration()) {
                if (w->closeButtonRect().contains(globalPos)) {
                    if (inCloseBtn) *inCloseBtn = true;
                    return w;
                }
                if (w->titleBarRect().contains(globalPos)) {
                    if (inTitleBar) *inTitleBar = true;
                    return w;
                }
            }
            return w;
        }
    }
    return nullptr;
}

bool QCanvas2dIntegration::drainBrowserEvents()
{
    bool handled = false;
    int ints[11];
    double dpr = 1.0;
    QByteArray str1(65536, '\0');
    char str2[128];

    static QElapsedTimer s_clock;
    if (!s_clock.isValid())
        s_clock.start();

    while (int evType = qcanvas2d_js_pop_event(ints, &dpr, str1.data(), str1.size(), str2, sizeof(str2))) {
        handled = true;
        const ulong ts = ulong(s_clock.elapsed());

        if (evType == EvResize) {
            const int cssW = ints[8];
            const int cssH = ints[9];
            m_screen->updateViewport(cssW, cssH, qreal(dpr));
            for (QCanvas2dWindow *w : m_windows)
                w->syncToScreenResize(m_screen->geometry());
            markAllDirty();
            continue;
        }

        if (evType == EvPaste) {
            m_clipboard->setBrowserPlainText(QString::fromUtf8(str1.constData()), ints[10] != 0);
            continue;
        }

        if (evType == EvHostCommand) {
            continue;
        }

        if (evType == EvBlur) {
            m_draggingWindow = nullptr;
            if (m_mouseGrabWindow) {
                QWindow *gw = m_mouseGrabWindow->window();
                m_mouseGrabWindow = nullptr;
                QWindowSystemInterface::handleMouseEvent(
                    gw, ts, QPoint(0, 0), QPoint(0, 0),
                    Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease, Qt::NoModifier);
            }
            continue;
        }

        const Qt::KeyboardModifiers mods = Qt::KeyboardModifiers(ints[5]);

        if (evType == EvKeyDown || evType == EvKeyUp) {
            QWindow *target = nullptr;
            if (QCanvas2dWindow *popup = topmostPopupWindow())
                target = popup->window();
            else if (QCanvas2dWindow *modal = activeModalWindow())
                target = modal->window();
            else
                target = QGuiApplication::focusWindow();

            if (!target && !m_windows.isEmpty())
                target = m_windows.last()->window();

            if (target) {
                QString text;
                const QString domKey = QString::fromUtf8(str1.constData());
                const QString domCode = QString::fromUtf8(str2);
                const int qtKey = mapDomKeyToQt(domKey, domCode, mods, &text);
                const quint32 physKey = physicalQtKeyFromDomCode(domCode);
                if (qtKey != Qt::Key_unknown || !text.isEmpty() || physKey != 0) {
                    const int effectiveKey = (qtKey != Qt::Key_unknown) ? qtKey : int(physKey);
                    QWindowSystemInterface::handleExtendedKeyEvent(
                        target, ts,
                        evType == EvKeyDown ? QEvent::KeyPress : QEvent::KeyRelease,
                        effectiveKey, mods,
                        /*nativeScanCode=*/1U, physKey, /*nativeModifiers=*/0U,
                        text, ints[10] != 0);
                }
            }
            continue;
        }

        // Mouse & Wheel events
        const QPoint globalPos(ints[1], ints[2]);
        const Qt::MouseButton btn = Qt::MouseButton(ints[3]);
        const Qt::MouseButtons btns = Qt::MouseButtons(ints[4]);
        m_screen->canvasCursor()->updatePosFromBrowser(globalPos);

        // Titlebar window drag in progress
        if (m_draggingWindow && !m_draggingWindow->isVisible())
            m_draggingWindow = nullptr;
        if (m_draggingWindow) {
            if (evType == EvMouseMove && (btns & Qt::LeftButton)) {
                const QPoint delta = globalPos - m_dragLastGlobal;
                m_dragLastGlobal = globalPos;
                m_draggingWindow->moveOuterBy(delta);
                continue;
            }
            if (evType == EvMouseUp) {
                m_draggingWindow = nullptr;
                continue;
            }
        }

        // 1. Active Qt::Popup grabs pointer (QMenu / QComboBox dropdown), else active mouse-button grab
        QCanvas2dWindow *targetWin = topmostPopupWindow();
        bool inTitleBar = false;
        bool inCloseBtn = false;

        if (!targetWin && m_mouseGrabWindow && m_mouseGrabWindow->isVisible()
            && (evType == EvMouseMove || evType == EvMouseUp)) {
            targetWin = m_mouseGrabWindow;
        }

        if (!targetWin) {
            QCanvas2dWindow *hit = windowAtPoint(globalPos, &inTitleBar, &inCloseBtn);
            if (QCanvas2dWindow *modal = activeModalWindow()) {
                // Allow interacting with modal window or transient children on top of it
                if (hit && (hit == modal || hit->window()->transientParent() == modal->window())) {
                    targetWin = hit;
                } else {
                    targetWin = modal;
                    inTitleBar = modal->hasDecoration() && modal->titleBarRect().contains(globalPos);
                    inCloseBtn = modal->hasDecoration() && modal->closeButtonRect().contains(globalPos);
                    if (evType == EvMouseDown && !modal->outerGeometry().contains(globalPos))
                        continue; // Swallow clicks outside modal dialog
                }
            } else {
                targetWin = hit;
            }
        }

        if (!targetWin) {
            if (m_hoverWindow) {
                QWindowSystemInterface::handleLeaveEvent(m_hoverWindow);
                m_hoverWindow = nullptr;
            }
            continue;
        }

        if (evType == EvMouseDown) {
            if (targetWin->window()->type() != Qt::Popup && targetWin->window()->type() != Qt::ToolTip) {
                raiseWindow(targetWin);
                if (QGuiApplication::focusWindow() != targetWin->window())
                    QWindowSystemInterface::handleWindowActivated(targetWin->window());
            }
            if (inCloseBtn && btn == Qt::LeftButton) {
                QWindowSystemInterface::handleCloseEvent(targetWin->window());
                continue;
            }
            if (inTitleBar && btn == Qt::LeftButton) {
                m_draggingWindow = targetWin;
                m_dragLastGlobal = globalPos;
                continue;
            }
            if (targetWin->window()->type() != Qt::Popup && targetWin->window()->type() != Qt::ToolTip)
                m_mouseGrabWindow = targetWin;
        } else if (evType == EvMouseUp && btns == Qt::NoButton) {
            m_mouseGrabWindow = nullptr;
        }

        QWindow *qw = targetWin->window();
        const QPoint localPos = globalPos - targetWin->geometry().topLeft();

        if (qw != m_hoverWindow) {
            QWindowSystemInterface::handleEnterLeaveEvent(qw, m_hoverWindow, localPos, globalPos);
            m_hoverWindow = qw;
        }

        if (evType == EvWheel) {
            const QPoint angleDelta(ints[6], ints[7]);
            const QPoint pixelDelta(ints[6] / 2, ints[7] / 2);
            QWindowSystemInterface::handleWheelEvent(qw, ts, localPos, globalPos, pixelDelta, angleDelta, mods);
        } else {
            QEvent::Type qtype = QEvent::MouseMove;
            if (evType == EvMouseDown) qtype = QEvent::MouseButtonPress;
            else if (evType == EvMouseUp) qtype = QEvent::MouseButtonRelease;

            QWindowSystemInterface::handleMouseEvent(qw, ts, localPos, globalPos, btns, btn, qtype, mods);
        }
    }

    return handled;
}

QT_END_NAMESPACE
