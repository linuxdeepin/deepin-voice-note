// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

// wpebridge.cpp — QML WPE 引擎桥实现。
//
// 重要：WPEQtView.h / WebKit 头会展开 glib/gio 头，其 signals 字段名与 Qt 的
// signals 宏冲突，故 gio/WPE 头必须在所有 Qt 头之前 include。

#include <gio/gio.h>
#include <wpe/WPEQtView.h>
#include <wpe/webkit.h>

#include "wpebridge.h"
#include "wpewebchanneltransport.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QMimeData>
#include <QMouseEvent>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QWebChannel>

Q_LOGGING_CATEGORY(wpeBridgeLog, "org.deepin.voice-note.wpe.bridge")

namespace {

QString jsStringLiteral(const QString &s)
{
    const QJsonDocument doc(QJsonArray{s});
    const QString arr = QString::fromUtf8(doc.toJson(QJsonDocument::Compact));
    // ["..."] → "..."
    return arr.mid(1, arr.size() - 2);
}

QString jsQuote(const QString &s)
{
    return jsStringLiteral(s);
}

}  // namespace

struct WpeBridge::ViewData {
    QPointer<WPEQtView> view;
    QPointer<QWebChannel> channel;
    QPointer<WpeWebChannelTransport> transport;
    bool createdHook = false;
    bool filterInstalled = false;
    bool fileAccess = true;
    qreal zoom = 1.0;
    QColor background;
};

WpeBridge *WpeBridge::instance()
{
    static WpeBridge bridge;
    return &bridge;
}

WpeBridge::WpeBridge(QObject *parent)
    : QObject(parent)
{
}

WpeBridge::~WpeBridge()
{
    qDeleteAll(m_views);
    m_views.clear();
}

WpeBridge::ViewData *WpeBridge::viewData(QObject *view)
{
    auto it = m_views.find(view);
    if (it != m_views.end()) {
        return it.value();
    }
    auto *data = new ViewData;
    m_views.insert(view, data);
    connect(view, &QObject::destroyed, this, [this, view]() {
        ViewData *d = m_views.take(view);
        delete d;
    });
    return data;
}

void WpeBridge::attach(QObject *view, QObject *webChannel)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe) {
        qCWarning(wpeBridgeLog) << "attach: not a WPEQtView:" << view;
        return;
    }
    ViewData *data = viewData(wpe);
    data->view = wpe;
    if (auto *channel = qobject_cast<QWebChannel *>(webChannel)) {
        data->channel = channel;
    }

    if (!data->filterInstalled) {
        wpe->installEventFilter(this);
        if (wpe->window()) {
            wpe->window()->installEventFilter(this);
        }
        connect(wpe, &QQuickItem::windowChanged, this, [this](QQuickWindow *w) {
            if (w) {
                w->installEventFilter(this);
            }
        });
        data->filterInstalled = true;
    }

    if (wpe->webView()) {
        ensureTransport(data);
    } else if (!data->createdHook) {
        data->createdHook = true;
        connect(wpe, &WPEQtView::webViewCreated, this, [this, data]() {
            ensureTransport(data);
        }, Qt::QueuedConnection);
    }
}

void WpeBridge::ensureTransport(ViewData *data)
{
    if (!data || !data->view || !data->view->webView()) {
        return;
    }
    auto *wpe = data->view.data();

    if (!data->transport) {
        auto *transport = new WpeWebChannelTransport(wpe);
        transport->attach(reinterpret_cast<qulonglong>(wpe->webView()));
        data->transport = transport;
        qCInfo(wpeBridgeLog) << "transport attached:" << transport->isAttached();
    }
    if (data->channel && data->transport) {
        data->channel->connectTo(data->transport);
    }

    // file:// 页面需要能读取本地图片等子资源（默认关闭）
    WebKitSettings *settings = webkit_web_view_get_settings(wpe->webView());
    if (settings) {
        webkit_settings_set_allow_file_access_from_file_urls(settings, data->fileAccess);
        webkit_settings_set_allow_universal_access_from_file_urls(settings, data->fileAccess);
    }
    if (data->background.isValid()) {
        const QColor c = data->background;
        WebKitColor color = { c.redF(), c.greenF(), c.blueF(), c.alphaF() };
        webkit_web_view_set_background_color(wpe->webView(), &color);
    }
    webkit_web_view_set_zoom_level(wpe->webView(), data->zoom);
}

void WpeBridge::setFileAccess(QObject *view, bool allow)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe) {
        return;
    }
    ViewData *data = viewData(wpe);
    data->fileAccess = allow;
    if (wpe->webView()) {
        WebKitSettings *settings = webkit_web_view_get_settings(wpe->webView());
        if (settings) {
            webkit_settings_set_allow_file_access_from_file_urls(settings, allow);
            webkit_settings_set_allow_universal_access_from_file_urls(settings, allow);
        }
    }
}

void WpeBridge::setZoomFactor(QObject *view, qreal factor)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe) {
        return;
    }
    ViewData *data = viewData(wpe);
    data->zoom = qBound<qreal>(0.1, factor, 10.0);
    if (wpe->webView()) {
        webkit_web_view_set_zoom_level(wpe->webView(), data->zoom);
    }
}

void WpeBridge::setBackgroundColor(QObject *view, const QColor &color)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe) {
        return;
    }
    ViewData *data = viewData(wpe);
    data->background = color;
    if (wpe->webView() && color.isValid()) {
        WebKitColor c = { color.redF(), color.greenF(), color.blueF(), color.alphaF() };
        webkit_web_view_set_background_color(wpe->webView(), &c);
    }
}

void WpeBridge::triggerWebAction(QObject *view, int action)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe || !wpe->webView()) {
        return;
    }
    QString script;
    switch (action) {
    case 4:  // Cut
        script = QStringLiteral("document.execCommand('cut');");
        break;
    case 5:  // Copy
        script = QStringLiteral("document.execCommand('copy');");
        break;
    case 7:  // Undo
        script = QStringLiteral("document.execCommand('undo');");
        break;
    case 8:  // Redo
        script = QStringLiteral("document.execCommand('redo');");
        break;
    case 9:  // SelectAll
        script = QStringLiteral("document.execCommand('selectAll');");
        break;
    case 10:  // Delete
        script = QStringLiteral("document.execCommand('delete');");
        break;
    case 6:      // Paste
    case 11: {   // PasteAndMatchStyle
        const QMimeData *mime = QApplication::clipboard()->mimeData();
        if (!mime) {
            return;
        }
        const bool plain = action == 11 || !mime->hasHtml();
        const QString payload = plain ? mime->text() : mime->html();
        if (payload.isEmpty()) {
            return;
        }
        script = plain
                ? QStringLiteral("document.execCommand('insertText', false, %1);").arg(jsQuote(payload))
                : QStringLiteral("document.execCommand('insertHTML', false, %1);").arg(jsQuote(payload));
        break;
    }
    default:
        return;
    }
    wpe->runJavaScript(script);
}

void WpeBridge::findText(QObject *view, const QString &text)
{
    auto *wpe = qobject_cast<WPEQtView *>(view);
    if (!wpe || !wpe->webView() || text.isEmpty()) {
        return;
    }
    wpe->runJavaScript(QStringLiteral("window.find(%1, false, false, true, false, true, false);")
                               .arg(jsQuote(text)));
}

// QML 统一 evaluate 入口：走 WebChannel transport（自带 webView 有效性守卫），
// 结果经 QJSEngine 转换后回传 QML 回调；视图未注册或 transport 未挂接时静默丢弃。
void WpeBridge::evaluate(QObject *view, const QString &script, const QJSValue &callback)
{
    ViewData *data = viewData(view);
    if (!data || !data->transport) {
        return;
    }
    if (!callback.isCallable()) {
        data->transport->evaluateScriptWithCallback(script, std::function<void(const QVariant &)>());
        return;
    }
    // 回调可能晚于 QML 视图/引擎销毁触发，弱引用引擎避免悬空调用
    QPointer<QQmlEngine> engine(qmlEngine(view));
    data->transport->evaluateScriptWithCallback(script, [engine, callback](const QVariant &result) {
        if (!engine) {
            return;
        }
        QJSValue cb = callback;
        if (cb.isCallable()) {
            QJSValueList args;
            args.append(engine->toScriptValue(result));
            cb.call(args);
        }
    });
}

bool WpeBridge::eventFilter(QObject *watched, QEvent *event)
{
    auto *wpe = qobject_cast<WPEQtView *>(watched);
    if (!wpe) {
        return QObject::eventFilter(watched, event);
    }

    QPoint position;
    bool request = false;
    if (event->type() == QEvent::MouseButtonPress) {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() == Qt::RightButton) {
            position = me->position().toPoint();
            request = true;
        }
    } else if (event->type() == QEvent::ContextMenu) {
        position = static_cast<QContextMenuEvent *>(event)->pos();
        request = true;
    }
    if (!request) {
        return QObject::eventFilter(watched, event);
    }

    ViewData *data = viewData(wpe);
    if (!data->transport) {
        return QObject::eventFilter(watched, event);
    }

    const QString script = QStringLiteral(
        "(function(x,y){"
        "var el=document.elementFromPoint(x,y)||document.body;"
        "var editable=!!(el&&(el.isContentEditable||(el.closest&&el.closest('[contenteditable]'))));"
        "var sel=window.getSelection();var text=sel?String(sel.toString()):'';"
        "var img=el&&el.closest?el.closest('img'):null;"
        "var link=el&&el.closest?el.closest('a'):null;"
        "var flags=0;"
        "if(editable)flags|=1;"
        "if(text){flags|=2;if(editable)flags|=4;}"
        "if(editable)flags|=8;"
        "if(text)flags|=16;"
        "flags|=32|64;"
        "return ({position:[Math.round(x),Math.round(y)],"
        "editFlags:flags,isContentEditable:editable,selectedText:text,"
        "mediaType:img?1:0,mediaUrl:img?String(img.src):'',"
        "linkUrl:link?String(link.href):''});})(%1,%2)")
        .arg(position.x()).arg(position.y());

    data->transport->evaluateScriptWithCallback(script, [this, wpe](const QVariant &result) {
        QVariantMap map;
        if (result.metaType().id() == QMetaType::QVariantMap) {
            map = result.toMap();
        } else {
            const QJsonDocument doc = QJsonDocument::fromJson(result.toString().toUtf8());
            if (!doc.isObject()) {
                return;
            }
            map = doc.toVariant().toMap();
        }
        // QML 侧习惯 req.position 为 QPoint
        const QVariantList pos = map.value(QStringLiteral("position")).toList();
        if (pos.size() == 2) {
            map.insert(QStringLiteral("position"),
                       QPoint(pos.at(0).toInt(), pos.at(1).toInt()));
        }
        Q_EMIT contextMenuRequested(wpe, map);
    });
    return QObject::eventFilter(watched, event);
}
