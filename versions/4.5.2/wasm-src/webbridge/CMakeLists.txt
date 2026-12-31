# SPDX-License-Identifier: GPL-3.0-only
declare_module(webbridge)

set(MODULE_SRC
    ${CMAKE_CURRENT_LIST_DIR}/webbridgemodule.cpp
    ${CMAKE_CURRENT_LIST_DIR}/webbridgemodule.h
    ${CMAKE_CURRENT_LIST_DIR}/webapi.cpp
    ${CMAKE_CURRENT_LIST_DIR}/webapi.h
    ${CMAKE_CURRENT_LIST_DIR}/internal/webinteractive.cpp
    ${CMAKE_CURRENT_LIST_DIR}/internal/webinteractive.h
)

setup_module()
