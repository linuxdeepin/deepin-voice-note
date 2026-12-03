// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick 2.15
import QtQuick.Window 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import org.deepin.dtk 1.0

Window {
    id: root

    property string filePath: ""
    property Window ownerWindow: null
    readonly property var targetScreen: ownerWindow && ownerWindow.screen ? ownerWindow.screen : Screen
    readonly property string imageSource: {
        if (filePath.length === 0) {
            return "";
        }
        if (filePath.indexOf("file://") === 0 || filePath.indexOf("qrc:/") === 0) {
            return filePath;
        }
        return "file://" + filePath;
    }

    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.BypassWindowManagerHint | Qt.Dialog | Qt.WindowStaysOnTopHint
    modality: Qt.ApplicationModal
    transientParent: ownerWindow
    visibility: Window.FullScreen
    x: targetScreen ? targetScreen.virtualX : 0
    y: targetScreen ? targetScreen.virtualY : 0
    height: targetScreen ? targetScreen.height : Screen.height
    width: targetScreen ? targetScreen.width : Screen.width

    MouseArea {
        anchors.fill: parent

        onClicked: {
            root.close();
        }
    }

    Rectangle {
        id: backRect

        anchors.fill: parent
        color: "#4D000000"
    }

    Image {
        id: img

        anchors.centerIn: backRect
        fillMode: Image.PreserveAspectFit
        source: root.imageSource
        z: 100

        property real displayScale: {
            if (sourceSize.width <= 0 || sourceSize.height <= 0)
                return 0;
            return Math.min(1, root.width * 0.8 / sourceSize.width,
                            root.height * 0.8 / sourceSize.height);
        }

        width: sourceSize.width * displayScale
        height: sourceSize.height * displayScale
    }

    Rectangle {
        id: back

        anchors.fill: img
        color: back.palette.window
        radius: 12
    }

    FloatingButton {
        id: closeBtn

        x: img.x + img.width - width / 2
        y: img.y - height / 2

        Accessible.name: "ClosePictureView"
        checked: false
        z: 100

        onClicked: {
            root.close();
        }

        icon {
            height: 24
            source: "qrc:/icons/view-close.svg"
            width: 24
        }
    }
}
