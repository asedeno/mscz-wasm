// SPDX-License-Identifier: MIT
// Minimal Qt 6 headless raster QPA plugin for Node.js WebAssembly CLI/daemon.
#include "qheadless.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QTimerEvent>
#include <QWindow>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <qpa/qwindowsysteminterface.h>

class QHeadlessFontDatabase : public QFreeTypeFontDatabase
{
public:
    void populateFontDatabase() override
    {
        QStringList dirs;
        const QByteArray envDir = qgetenv("QT_QPA_FONTDIR");
        if (!envDir.isEmpty()) {
            dirs << QString::fromUtf8(envDir);
        }
        dirs << QStringLiteral("/usr/share/mscore-4.5/fonts")
             << QStringLiteral("/usr/share/fonts");

        for (const QString& root : dirs) {
            QDir d(root);
            if (!d.exists()) {
                continue;
            }
            QDirIterator it(root, QStringList() << QStringLiteral("*.ttf") << QStringLiteral("*.otf") << QStringLiteral("*.ttc"),
                            QDir::Files, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString path = it.next();
                QFile f(path);
                if (f.open(QIODevice::ReadOnly)) {
                    const QByteArray data = f.readAll();
                    if (!data.isEmpty()) {
                        addTTFile(data, path.toUtf8());
                    }
                }
            }
        }
    }

    QFont defaultFont() const override
    {
        return QFont(QStringLiteral("Edwin"), 10);
    }

    bool fontsAlwaysScalable() const override { return true; }
};

QHeadlessBackingStore::QHeadlessBackingStore(QWindow* window)
    : QPlatformBackingStore(window)
{
}

void QHeadlessBackingStore::flush(QWindow*, const QRegion&, const QPoint&)
{
}

void QHeadlessBackingStore::resize(const QSize& size, const QRegion&)
{
    if (m_image.size() != size) {
        m_image = QImage(size, QImage::Format_ARGB32_Premultiplied);
        m_image.fill(Qt::transparent);
    }
}

static qint64 nowMs()
{
    static QElapsedTimer s_timer;
    if (!s_timer.isValid()) {
        s_timer.start();
    }
    return s_timer.elapsed();
}

QHeadlessEventDispatcher::QHeadlessEventDispatcher(QObject* parent)
    : QAbstractEventDispatcher(parent)
{
}

bool QHeadlessEventDispatcher::processEvents(QEventLoop::ProcessEventsFlags flags)
{
    m_interrupted = false;
    QCoreApplication::sendPostedEvents();

    bool didWork = false;
    if (!(flags & QEventLoop::ExcludeUserInputEvents)) {
        didWork |= QWindowSystemInterface::sendWindowSystemEvents(flags);
    }

    if (!(flags & QEventLoop::X11ExcludeTimers) && !m_timers.isEmpty()) {
        const qint64 now = nowMs();
        QList<TimerEntry> due;
        for (TimerEntry& t : m_timers) {
            if (t.nextFireMs <= now) {
                due.append(t);
                t.nextFireMs = now + qMax<qint64>(1, t.intervalMs);
            }
        }
        for (const TimerEntry& t : due) {
            if (m_interrupted) {
                break;
            }
            // Verify timer is still registered
            bool stillActive = false;
            for (const TimerEntry& cur : m_timers) {
                if (cur.id == t.id && cur.object == t.object) {
                    stillActive = true;
                    break;
                }
            }
            if (stillActive && t.object) {
                QTimerEvent ev(t.id);
                QCoreApplication::sendEvent(t.object, &ev);
                didWork = true;
            }
        }
    }

    QCoreApplication::sendPostedEvents();
    return didWork;
}

void QHeadlessEventDispatcher::registerSocketNotifier(QSocketNotifier*) {}
void QHeadlessEventDispatcher::unregisterSocketNotifier(QSocketNotifier*) {}

void QHeadlessEventDispatcher::registerTimer(int timerId, qint64 interval, Qt::TimerType timerType, QObject* object)
{
    TimerEntry e;
    e.id = timerId;
    e.intervalMs = interval;
    e.type = timerType;
    e.object = object;
    e.nextFireMs = nowMs() + interval;
    m_timers.append(e);
}

bool QHeadlessEventDispatcher::unregisterTimer(int timerId)
{
    for (int i = 0; i < m_timers.size(); ++i) {
        if (m_timers[i].id == timerId) {
            m_timers.removeAt(i);
            return true;
        }
    }
    return false;
}

bool QHeadlessEventDispatcher::unregisterTimers(QObject* object)
{
    bool removed = false;
    for (int i = m_timers.size() - 1; i >= 0; --i) {
        if (m_timers[i].object == object) {
            m_timers.removeAt(i);
            removed = true;
        }
    }
    return removed;
}

QList<QAbstractEventDispatcher::TimerInfo> QHeadlessEventDispatcher::registeredTimers(QObject* object) const
{
    QList<TimerInfo> result;
    for (const TimerEntry& t : m_timers) {
        if (t.object == object) {
            result.append(TimerInfo(t.id, int(t.intervalMs), t.type));
        }
    }
    return result;
}

int QHeadlessEventDispatcher::remainingTime(int timerId)
{
    const qint64 now = nowMs();
    for (const TimerEntry& t : m_timers) {
        if (t.id == timerId) {
            return int(qMax<qint64>(0, t.nextFireMs - now));
        }
    }
    return -1;
}

void QHeadlessEventDispatcher::wakeUp() {}
void QHeadlessEventDispatcher::interrupt() { m_interrupted = true; }

QHeadlessIntegration::QHeadlessIntegration()
    : m_screen(new QHeadlessScreen())
    , m_fontDb(new QHeadlessFontDatabase())
{
    QWindowSystemInterface::handleScreenAdded(m_screen);
}

QHeadlessIntegration::~QHeadlessIntegration()
{
    QWindowSystemInterface::handleScreenRemoved(m_screen);
    delete m_fontDb;
}

bool QHeadlessIntegration::hasCapability(QPlatformIntegration::Capability cap) const
{
    switch (cap) {
    case ThreadedPixmaps:
    case OpenGL:
    case ThreadedOpenGL:
    case RasterGLSurface:
    case WindowManagement:
        return false;
    default:
        return QPlatformIntegration::hasCapability(cap);
    }
}

QPlatformWindow* QHeadlessIntegration::createPlatformWindow(QWindow* window) const
{
    return new QHeadlessWindow(window);
}

QPlatformBackingStore* QHeadlessIntegration::createPlatformBackingStore(QWindow* window) const
{
    return new QHeadlessBackingStore(window);
}

QAbstractEventDispatcher* QHeadlessIntegration::createEventDispatcher() const
{
    return new QHeadlessEventDispatcher();
}

QPlatformFontDatabase* QHeadlessIntegration::fontDatabase() const
{
    return m_fontDb;
}

QPlatformIntegration* QHeadlessIntegrationPlugin::create(const QString& system, const QStringList&, int&, char**)
{
    if (system.compare(QStringLiteral("headless"), Qt::CaseInsensitive) == 0
        || system.compare(QStringLiteral("offscreen"), Qt::CaseInsensitive) == 0
        || system.compare(QStringLiteral("minimal"), Qt::CaseInsensitive) == 0) {
        return new QHeadlessIntegration();
    }
    return nullptr;
}
