// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

// WpeWebEngineView.qml — QML 侧的 WPE 网页视图，替代 QtWebEngine 的 WebEngineView。
//
// 对上层暴露 WebEngineView 常用子集（webChannel/backgroundColor/zoomFactor/
// settings/contextMenuRequested/triggerWebAction/findText/runJavaScript/loadHtml/
// loadingChanged/url），具体引擎交互由 C++ 的 WpeBridge 完成。

import QtQuick 2.15
import org.wpewebkit.qtwpe 1.0
import VNote 1.0

WPEView {
    id: root

    // 与 QtWebEngine 的 WebEngineView.webChannel 对齐
    property QtObject webChannel
    property color backgroundColor: "white"
    property real zoomFactor: 1.0
    // 与 QtWebEngine 的 settings.localContentCanAccessFileUrls 对齐
    property bool localContentCanAccessFileUrls: true

    signal contextMenuRequested(var request)

    onWebChannelChanged: WpeBridge.attach(root, webChannel)
    onBackgroundColorChanged: WpeBridge.setBackgroundColor(root, backgroundColor)
    onZoomFactorChanged: WpeBridge.setZoomFactor(root, zoomFactor)

    Connections {
        target: WpeBridge
        function onContextMenuRequested(view, request) {
            if (view === root) {
                root.contextMenuRequested(request)
            }
        }
    }

    Component.onCompleted: {
        WpeBridge.attach(root, webChannel)
        WpeBridge.setFileAccess(root, localContentCanAccessFileUrls)
        WpeBridge.setBackgroundColor(root, backgroundColor)
        WpeBridge.setZoomFactor(root, zoomFactor)
    }

    // 兼容 QWebEnginePage::WebAction 数值
    function triggerWebAction(action) {
        WpeBridge.triggerWebAction(root, action)
    }

    function findText(text) {
        WpeBridge.findText(root, text)
    }
}
