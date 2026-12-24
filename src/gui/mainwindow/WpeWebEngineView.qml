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

    // WPE 视图的底层 webView 异步创建、页面异步加载：就绪前 QML 直接调
    // WPEQtView::runJavaScript 会命中其内部对 NULL webView 的
    // WEBKIT_IS_WEB_VIEW 断言并丢失脚本。这里提供 runJs：页面首次
    // 加载成功(LoadSucceededStatus)前暂存队列，之后经 WpeBridge.evaluate
    // （WebChannel transport 通道，自带 webView 有效性守卫）执行。
    // 注意 QML 函数无法覆盖 C++ slot，因此用独立名字 runJs，
    // 由调用方显式改调本函数。
    property bool webViewReady: false
    property var pendingJs: []

    onLoadingChanged: function(loadRequest) {
        if (!root.webViewReady && loadRequest
                && loadRequest.status === WPEView.LoadSucceededStatus) {
            root.webViewReady = true
            var pend = root.pendingJs
            root.pendingJs = []
            for (var i = 0; i < pend.length; ++i) {
                WpeBridge.evaluate(root, pend[i].s, pend[i].c)
            }
        }
    }

    function runJs(script, callback) {
        var cb = callback === undefined ? undefined : callback
        if (root.webViewReady) {
            WpeBridge.evaluate(root, script, cb)
            return
        }
        root.pendingJs.push({ s: script, c: cb })
    }
}
