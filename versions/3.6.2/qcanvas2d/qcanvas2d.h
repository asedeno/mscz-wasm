//=============================================================================
//  Clean-room HTML5 Canvas 2D Raster QPA Plugin for Qt 5 (WebAssembly)
//  SPDX-License-Identifier: MIT
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//=============================================================================

#ifndef QCANVAS2D_H
#define QCANVAS2D_H

#include <QtCore/QAbstractEventDispatcher>
#include <QtCore/QHash>
#include <QtCore/QScopedPointer>
#include <QtCore/QVector>
#include <QtCore/private/qtimerinfo_unix_p.h>
#include <QtGui/QImage>
#include <QtGui/QRegion>

#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformclipboard.h>
#include <qpa/qplatformcursor.h>
#include <qpa/qplatformdrag.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformnativeinterface.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformservices.h>
#include <qpa/qplatformtheme.h>
#include <qpa/qplatformwindow.h>

#include <QtFontDatabaseSupport/private/qfreetypefontdatabase_p.h>

QT_BEGIN_NAMESPACE

class QCanvas2dWindow;
class QCanvas2dBackingStore;
class QCanvas2dIntegration;

class QCanvas2dCursor : public QPlatformCursor
{
public:
    QPoint pos() const override { return m_pos; }
    void setPos(const QPoint &pos) override { m_pos = pos; }
#ifndef QT_NO_CURSOR
    void changeCursor(QCursor *windowCursor, QWindow *window) override;
#endif
    void updatePosFromBrowser(const QPoint &pos) { m_pos = pos; }

private:
    QPoint m_pos { 0, 0 };
};

class QCanvas2dScreen : public QPlatformScreen
{
public:
    QCanvas2dScreen(int cssWidth, int cssHeight, qreal dpr);

    QRect geometry() const override { return m_geometry; }
    QRect availableGeometry() const override { return m_geometry; }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGBA8888_Premultiplied; }
    qreal devicePixelRatio() const override { return m_dpr; }
    QDpi logicalDpi() const override { return QDpi(96.0, 96.0); }
    QPlatformCursor *cursor() const override { return m_cursor.data(); }
    QPixmap grabWindow(WId window, int x, int y, int width, int height) const override;

    void updateViewport(int cssWidth, int cssHeight, qreal dpr);
    QCanvas2dCursor *canvasCursor() const { return m_cursor.data(); }

private:
    QRect m_geometry;
    qreal m_dpr { 1.0 };
    QScopedPointer<QCanvas2dCursor> m_cursor;
};

class QCanvas2dClipboard : public QPlatformClipboard
{
public:
    QCanvas2dClipboard() = default;
    ~QCanvas2dClipboard() override;

    QMimeData *mimeData(QClipboard::Mode mode = QClipboard::Clipboard) override;
    void setMimeData(QMimeData *data, QClipboard::Mode mode = QClipboard::Clipboard) override;
    bool supportsMode(QClipboard::Mode mode) const override;
    bool ownsMode(QClipboard::Mode mode) const override;

    void setBrowserPlainText(const QString &text, bool allowOverwriteRich);

private:
    QMimeData *m_data { nullptr };
    bool m_ownsRichInternal { false };
};

class QCanvas2dFontDatabase : public QFreeTypeFontDatabase
{
public:
    void populateFontDatabase() override;
    QFont defaultFont() const override;
    QStringList fallbacksForFamily(const QString &family, QFont::Style style,
                                   QFont::StyleHint styleHint, QChar::Script script) const override;
};

class QCanvas2dWindow : public QPlatformWindow
{
public:
    explicit QCanvas2dWindow(QWindow *window);
    ~QCanvas2dWindow() override;

    void setGeometry(const QRect &rect) override;
    void setWindowState(Qt::WindowStates state) override;
    void setVisible(bool visible) override;
    void requestActivateWindow() override;
    void raise() override;
    void lower() override;
    void setWindowTitle(const QString &title) override;
    QMargins frameMargins() const override { return m_margins; }
    qreal devicePixelRatio() const override;
    WId winId() const override { return m_winId; }
    void propagateSizeHints() override;

    bool isVisible() const { return m_visible; }
    bool hasDecoration() const { return m_decorated; }
    bool isPrimaryMainWindow() const { return m_isMain; }
    QRect outerGeometry() const;
    QRect paintedGeometry() const;
    QRect closeButtonRect() const;
    QRect titleBarRect() const;
    QString title() const { return m_title; }
    void syncToScreenResize(const QRect &screenRect);
    void moveOuterBy(const QPoint &delta);

    void setBackingStore(QCanvas2dBackingStore *store) { m_backingStore = store; }
    QCanvas2dBackingStore *backingStore() const { return m_backingStore; }

private:
    void updateDecorationPolicy();
    void applyGeometry(const QRect &rect);

    WId m_winId { 0 };
    QRect m_normalGeometry;
    QMargins m_margins;
    QString m_title;
    Qt::WindowStates m_windowState { Qt::WindowNoState };
    bool m_visible { false };
    bool m_decorated { false };
    bool m_isMain { false };
    QCanvas2dBackingStore *m_backingStore { nullptr };
};

class QCanvas2dBackingStore : public QPlatformBackingStore
{
public:
    explicit QCanvas2dBackingStore(QWindow *window);
    ~QCanvas2dBackingStore() override;

    QPaintDevice *paintDevice() override { return &m_image; }
    void flush(QWindow *window, const QRegion &region, const QPoint &offset) override;
    void resize(const QSize &size, const QRegion &staticContents) override;
    bool scroll(const QRegion &area, int dx, int dy) override;

    const QImage &image() const { return m_image; }
    void ensureDevicePixelRatio();

private:
    QImage m_image;
    QSize m_logicalSize;
};

class QCanvas2dEventDispatcher : public QAbstractEventDispatcher
{
    Q_OBJECT
public:
    explicit QCanvas2dEventDispatcher(QObject *parent = nullptr);
    ~QCanvas2dEventDispatcher() override = default;

    bool processEvents(QEventLoop::ProcessEventsFlags flags) override;
    bool hasPendingEvents() override;

    void registerSocketNotifier(QSocketNotifier *notifier) override;
    void unregisterSocketNotifier(QSocketNotifier *notifier) override;

    void registerTimer(int timerId, int interval, Qt::TimerType timerType, QObject *object) override;
    bool unregisterTimer(int timerId) override;
    bool unregisterTimers(QObject *object) override;
    QList<TimerInfo> registeredTimers(QObject *object) const override;
    int remainingTime(int timerId) override;

    void wakeUp() override;
    void interrupt() override;
    void flush() override;

private:
    QTimerInfoList m_timerList;
    bool m_interrupted { false };
};

class QCanvas2dIntegration : public QPlatformIntegration
{
public:
    QCanvas2dIntegration();
    ~QCanvas2dIntegration() override;

    static QCanvas2dIntegration *instance() { return s_instance; }

    void initialize() override;
    bool hasCapability(Capability cap) const override;

    QPlatformWindow *createPlatformWindow(QWindow *window) const override;
    QPlatformBackingStore *createPlatformBackingStore(QWindow *window) const override;
    QAbstractEventDispatcher *createEventDispatcher() const override;
    QPlatformFontDatabase *fontDatabase() const override { return m_fontDatabase.data(); }
    QPlatformClipboard *clipboard() const override { return m_clipboard.data(); }
#if QT_CONFIG(draganddrop)
    QPlatformDrag *drag() const override { return m_drag.data(); }
#endif
    QPlatformInputContext *inputContext() const override { return m_inputContext.data(); }
    QPlatformServices *services() const override { return m_services.data(); }
    QPlatformNativeInterface *nativeInterface() const override { return m_nativeInterface.data(); }
    QStringList themeNames() const override;
    QPlatformTheme *createPlatformTheme(const QString &name) const override;
    QList<int> possibleKeys(const QKeyEvent *event) const override;

    QCanvas2dScreen *primaryCanvasScreen() const { return m_screen; }
    QCanvas2dClipboard *canvasClipboard() const { return m_clipboard.data(); }

    void registerWindow(QCanvas2dWindow *win);
    void unregisterWindow(QCanvas2dWindow *win);
    void raiseWindow(QCanvas2dWindow *win);
    void lowerWindow(QCanvas2dWindow *win);
    const QVector<QCanvas2dWindow *> &windowStack() const { return m_windows; }

    void markDirty(const QRect &logicalRect);
    void markAllDirty();
    void compositeAndBlitIfDirty();

    bool drainBrowserEvents();

private:
    QCanvas2dWindow *topmostPopupWindow() const;
    QCanvas2dWindow *activeModalWindow() const;
    QCanvas2dWindow *windowAtPoint(const QPoint &globalPos, bool *inTitleBar = nullptr, bool *inCloseBtn = nullptr) const;

    static QCanvas2dIntegration *s_instance;

    QCanvas2dScreen *m_screen { nullptr };
    QScopedPointer<QCanvas2dFontDatabase> m_fontDatabase;
    QScopedPointer<QCanvas2dClipboard> m_clipboard;
#if QT_CONFIG(draganddrop)
    QScopedPointer<QPlatformDrag> m_drag;
#endif
    QScopedPointer<QPlatformInputContext> m_inputContext;
    QScopedPointer<QPlatformServices> m_services;
    QScopedPointer<QPlatformNativeInterface> m_nativeInterface;

    QVector<QCanvas2dWindow *> m_windows;
    QImage m_composite;
    QRect m_dirtyLogical;
    bool m_allDirty { true };

    // Window titlebar drag & cross-window pointer capture state
    QCanvas2dWindow *m_draggingWindow { nullptr };
    QCanvas2dWindow *m_mouseGrabWindow { nullptr };
    QPoint m_dragLastGlobal;
    QWindow *m_hoverWindow { nullptr };
};

QT_END_NAMESPACE

#endif // QCANVAS2D_H
