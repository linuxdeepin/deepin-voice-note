// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

// wpebridge.h — QML 侧 WPE 引擎桥（纯 Qt 头，不暴露任何 WPE/gio 类型）。
//
// QML 组件 WpeWebEngineView.qml 基于 org.wpewebkit.qtwpe 的 WPEQtView，
// 本类负责 C++ 侧配套：WebChannel 传输桥、file 访问策略、缩放/底色、
// 右键上下文信息采集以及 WebAction 兼容映射。

#ifndef VOICE_NOTE_WEBKIT_WPEBRIDGE_H
#define VOICE_NOTE_WEBKIT_WPEBRIDGE_H

#include <QObject>
#include <QColor>
#include <QPoint>
#include <QVariantMap>
#include <QJSValue>

namespace WpeContextMenu {
// 与 WebEngineContextMenuData::EditFlags 的语义对齐（QML 里按位判断：
// 1 全选 / 2 复制 / 4 剪切 / 8 粘贴 / 16 删除）。
enum EditFlag {
    CanSelectAll = 0x1,
    CanCopy = 0x2,
    CanCut = 0x4,
    CanPaste = 0x8,
    CanDelete = 0x10,
    CanUndo = 0x20,
    CanRedo = 0x40,
    CanEditRichly = 0x80,
};
Q_DECLARE_FLAGS(EditFlags, EditFlag)
}  // namespace WpeContextMenu

Q_DECLARE_OPERATORS_FOR_FLAGS(WpeContextMenu::EditFlags)

namespace WpeWebAction {
// 与 QWebEnginePage::WebAction 数值保持一致，便于沿用既有 QML/C++ 调用。
enum Action {
    Cut = 4,
    Copy = 5,
    Paste = 6,
    Undo = 7,
    Redo = 8,
    SelectAll = 9,
    Delete = 10,
    PasteAndMatchStyle = 11,
};
}  // namespace WpeWebAction

class WpeBridge : public QObject
{
    Q_OBJECT
public:
    static WpeBridge *instance();

    // view 为 QML 的 WPEQtView；webChannel 为 QtWebChannel 的 QWebChannel。
    Q_INVOKABLE void attach(QObject *view, QObject *webChannel);
    Q_INVOKABLE void setFileAccess(QObject *view, bool allow);
    Q_INVOKABLE void setZoomFactor(QObject *view, qreal factor);
    Q_INVOKABLE void setBackgroundColor(QObject *view, const QColor &color);
    // 兼容 QWebEnginePage::WebAction 数值（4 剪切 / 5 复制 / 6 粘贴 /
    // 7 撤销 / 8 重做 / 9 全选 / 10 删除 / 11 粘贴并匹配样式）。
    Q_INVOKABLE void triggerWebAction(QObject *view, int action);
    Q_INVOKABLE void findText(QObject *view, const QString &text);
    // 统一 evaluate 入口：webView 未就绪前 QML 侧把脚本暂存在
    // WpeWebEngineView 的队列里，就绪后经本入口走 WebChannel transport
    // 执行（transport 自带 webView 有效性守卫，避开 WPEQtView::
    // runJavaScript 对未创建 webView 的断言路径）。
    Q_INVOKABLE void evaluate(QObject *view, const QString &script, const QJSValue &callback);

Q_SIGNALS:
    // 右键上下文：request 为 JS 对象的 QVariantMap 镜像
    // （position/editFlags/isContentEditable/selectedText/mediaType/mediaUrl/linkUrl）。
    void contextMenuRequested(QObject *view, const QVariantMap &request);

private:
    explicit WpeBridge(QObject *parent = nullptr);
    ~WpeBridge() override;

    struct ViewData;
    ViewData *viewData(QObject *view);
    void ensureTransport(ViewData *data);
    bool eventFilter(QObject *watched, QEvent *event) override;

    QHash<QObject *, ViewData *> m_views;
};

#endif   // VOICE_NOTE_WEBKIT_WPEBRIDGE_H
