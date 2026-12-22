# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.16)

add_library(qheadless STATIC
    qheadless.h
    qheadless.cpp
    headless.json
)

set_target_properties(qheadless PROPERTIES AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui GuiPrivate)

target_compile_definitions(qheadless PRIVATE
    QT_STATICPLUGIN
)

target_link_libraries(qheadless PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::GuiPrivate
)
