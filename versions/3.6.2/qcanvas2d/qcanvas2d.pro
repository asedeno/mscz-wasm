# SPDX-License-Identifier: MIT
TARGET = qcanvas2d

QT += core-private gui-private fontdatabase_support-private

DEFINES += QT_NO_FOREACH

SOURCES = \
    main.cpp \
    qcanvas2d.cpp

HEADERS = \
    qcanvas2d.h

OTHER_FILES += canvas2d.json

PLUGIN_TYPE = platforms
PLUGIN_CLASS_NAME = QCanvas2dIntegrationPlugin
!equals(TARGET, $$QT_DEFAULT_QPA_PLUGIN): PLUGIN_EXTENDS = -
load(qt_plugin)
