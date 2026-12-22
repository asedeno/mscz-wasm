//=============================================================================
//  Clean-room HTML5 Canvas 2D Raster QPA Plugin for Qt 5 (WebAssembly)
//  SPDX-License-Identifier: MIT
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//=============================================================================

#include <qpa/qplatformintegrationplugin.h>
#include "qcanvas2d.h"

QT_BEGIN_NAMESPACE

class QCanvas2dIntegrationPlugin : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "canvas2d.json")
public:
    QPlatformIntegration *create(const QString &system, const QStringList &paramList) override
    {
        Q_UNUSED(paramList);
        if (system.compare(QLatin1String("canvas2d"), Qt::CaseInsensitive) == 0)
            return new QCanvas2dIntegration();
        return nullptr;
    }
};

QT_END_NAMESPACE

#include "main.moc"
