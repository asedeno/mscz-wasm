// SPDX-License-Identifier: MIT
// Minimal Qt 6 headless raster QPA plugin for Node.js WebAssembly CLI/daemon.
#pragma once

#include <QAbstractEventDispatcher>
#include <QImage>
#include <QList>
#include <QObject>
#include <QRect>
#include <QString>
#include <QStringList>
#include <qpa/qplatformbackingstore.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>
#include <qpa/qplatformscreen.h>
#include <qpa/qplatformwindow.h>

class QHeadlessFontDatabase;

class QHeadlessScreen : public QPlatformScreen
{
public:
    QRect geometry() const override { return QRect(0, 0, 1280, 900); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_ARGB32_Premultiplied; }
    QDpi logicalDpi() const override { return QDpi(96.0, 96.0); }
    QDpi logicalBaseDpi() const override { return QDpi(96.0, 96.0); }
    qreal devicePixelRatio() const override { return 1.0; }
};

class QHeadlessWindow : public QPlatformWindow
{
public:
    explicit QHeadlessWindow(QWindow* window) : QPlatformWindow(window) {}
};

class QHeadlessBackingStore : public QPlatformBackingStore
{
public:
    explicit QHeadlessBackingStore(QWindow* window);
    QPaintDevice* paintDevice() override { return &m_image; }
    void flush(QWindow* window, const QRegion& region, const QPoint& offset) override;
    void resize(const QSize& size, const QRegion& staticContents) override;

private:
    QImage m_image;
};

class QHeadlessEventDispatcher : public QAbstractEventDispatcher
{
    Q_OBJECT

public:
    explicit QHeadlessEventDispatcher(QObject* parent = nullptr);
    ~QHeadlessEventDispatcher() override = default;

    bool processEvents(QEventLoop::ProcessEventsFlags flags) override;

    void registerSocketNotifier(QSocketNotifier* notifier) override;
    void unregisterSocketNotifier(QSocketNotifier* notifier) override;

    void registerTimer(int timerId, qint64 interval, Qt::TimerType timerType, QObject* object) override;
    bool unregisterTimer(int timerId) override;
    bool unregisterTimers(QObject* object) override;
    QList<TimerInfo> registeredTimers(QObject* object) const override;
    int remainingTime(int timerId) override;

    void wakeUp() override;
    void interrupt() override;

private:
    struct TimerEntry {
        int id = 0;
        qint64 intervalMs = 0;
        Qt::TimerType type = Qt::CoarseTimer;
        QObject* object = nullptr;
        qint64 nextFireMs = 0;
    };

    QList<TimerEntry> m_timers;
    bool m_interrupted = false;
};

class QHeadlessIntegration : public QPlatformIntegration
{
public:
    QHeadlessIntegration();
    ~QHeadlessIntegration() override;

    bool hasCapability(QPlatformIntegration::Capability cap) const override;
    QPlatformWindow* createPlatformWindow(QWindow* window) const override;
    QPlatformBackingStore* createPlatformBackingStore(QWindow* window) const override;
    QAbstractEventDispatcher* createEventDispatcher() const override;
    QPlatformFontDatabase* fontDatabase() const override;

private:
    QHeadlessScreen* m_screen = nullptr;
    QHeadlessFontDatabase* m_fontDb = nullptr;
};

class QHeadlessIntegrationPlugin : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "headless.json")

public:
    QPlatformIntegration* create(const QString& system, const QStringList& paramList, int& argc, char** argv) override;
};
