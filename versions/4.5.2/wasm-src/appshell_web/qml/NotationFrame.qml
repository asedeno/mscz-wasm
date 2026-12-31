/*
 * SPDX-License-Identifier: GPL-3.0-only
 * MuseScore-Studio-CLA-applies
 *
 * MuseScore Studio
 * Music Composition & Notation
 *
 * Copyright (C) 2025 MuseScore Limited
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

import Muse.Ui 1.0
import Muse.UiComponents 1.0

import MuseScore.NotationScene 1.0
import MuseScore.Palette 1.0
import MuseScore.InstrumentsScene 1.0
import MuseScore.Inspector 1.0

Item {
    id: root

    property bool isCompact: root.width < 700
    property bool sidebarOpen: !isCompact

    onIsCompactChanged: {
        sidebarOpen = !isCompact
    }

    Item {
        id: toolbars

        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.max(notToolBar.height, 32)
        clip: true

        FlatButton {
            id: sidebarToggleBtn
            anchors.left: parent.left
            anchors.leftMargin: 4
            anchors.verticalCenter: parent.verticalCenter
            text: root.sidebarOpen ? "\u00ab" : "\u2630"
            toolTipTitle: root.sidebarOpen ? "Hide panels" : "Show panels"
            isNarrow: true
            margins: 8
            accentButton: root.isCompact && root.sidebarOpen
            onClicked: root.sidebarOpen = !root.sidebarOpen
        }

        NoteInputBar {
            id: notToolBar
            anchors.left: sidebarToggleBtn.right
            anchors.leftMargin: 4
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    NotationView {
        id: notationView
        name: "MainNotationView"

        anchors.top: toolbars.bottom
        anchors.left: (!root.isCompact && root.sidebarOpen) ? leftPanel.right : parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom

        isNavigatorVisible: false
        isBraillePanelVisible: false
        isMainView: true
    }

    Rectangle {
        id: drawerScrim
        visible: root.isCompact && root.sidebarOpen
        z: 9
        anchors.top: toolbars.bottom
        anchors.bottom: parent.bottom
        anchors.left: leftPanel.right
        anchors.right: parent.right
        color: "#66000000"

        MouseArea {
            anchors.fill: parent
            onClicked: root.sidebarOpen = false
            onWheel: function(wheel) { wheel.accepted = true }
        }
    }

    Rectangle {
        id: leftPanel
        visible: root.sidebarOpen
        z: 10
        anchors.top: toolbars.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: root.isCompact ? Math.min(300, Math.max(220, root.width - 40)) : 300
        color: ui.theme.backgroundPrimaryColor
        border.width: root.isCompact ? 1 : 0
        border.color: ui.theme.strokeColor

        MouseArea {
            anchors.fill: parent
            onWheel: function(wheel) { wheel.accepted = true }
        }

        StyledTabBar {
            id: bar
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 16

            StyledTabButton {
                text: qsTrc("appshell", "Palettes")
            }
            StyledTabButton {
                text: qsTrc("appshell", "Layout")
            }
            StyledTabButton {
                text:  qsTrc("appshell", "Properties")
            }
        }

        StackLayout {
            anchors.top: bar.bottom
            anchors.topMargin: 8
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            currentIndex: bar.currentIndex

            PalettesPanel {

            }

            LayoutPanel {

            }

            InspectorForm {
                notationView: notationView.paintView
            }
        }
    }

}
