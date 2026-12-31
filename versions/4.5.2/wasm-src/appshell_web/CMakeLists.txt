# SPDX-License-Identifier: GPL-3.0-only
# Trimmed single-threaded WebAssembly AppShell module for MuseScore Studio 4.5.2.

declare_module(appshell)

configure_file(
    ${CMAKE_CURRENT_LIST_DIR}/appshell.qrc.in
    ${CMAKE_CURRENT_BINARY_DIR}/appshell.qrc
    @ONLY
)
set(MODULE_QRC ${CMAKE_CURRENT_BINARY_DIR}/appshell.qrc)
set(MODULE_QML_IMPORT ${CMAKE_CURRENT_LIST_DIR}/qml)

set(MODULE_SRC
    ${CMAKE_CURRENT_LIST_DIR}/appshellmodule.cpp
    ${CMAKE_CURRENT_LIST_DIR}/appshellmodule.h
    ${CMAKE_CURRENT_LIST_DIR}/internal/startupscenario.cpp
    ${CMAKE_CURRENT_LIST_DIR}/internal/startupscenario.h
    ${CMAKE_CURRENT_LIST_DIR}/view/appmenumodel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view/appmenumodel.h
    ${CMAKE_CURRENT_LIST_DIR}/view/navigableappmenumodel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/view/navigableappmenumodel.h
)

find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)

set(MODULE_LINK
    muse::ui
    muse::uicomponents
    Qt6::GuiPrivate
)

set(MODULE_INCLUDE_PRIVATE
    ${Qt6Gui_PRIVATE_INCLUDE_DIRS}
    ${PROJECT_SOURCE_DIR}/src/appshell
)

if (QT_SUPPORT)
    list(APPEND MODULE_LINK Qt::Quick)
endif()

setup_module()
