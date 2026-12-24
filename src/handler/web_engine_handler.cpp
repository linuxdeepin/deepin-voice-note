// SPDX-FileCopyrightText: 2024 - 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "web_engine_handler.h"
#include "ddlog.h"
#include "jscontent.h"
#include "metadataparser.h"
#include "vnoteitem.h"
#include "actionmanager.h"
#include "vtextspeechandtrmanager.h"
#include "voice_player_handler.h"
#include "voice_to_text_handler.h"
#include "voice_to_text_task_manager.h"
#include "voice_recoder_handler.h"
#include "setting.h"
#include "globaldef.h"
#include "common/utils.h"
#include "common/VNoteMainManager.h"
#include "common/tiptapchannelbridge.h"

#include <QApplication>
#include <QCursor>
#include <QDBusInterface>
#include <QBuffer>
#include <QDBusPendingReply>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCollator>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QTimer>
#include <QCursor>
#include <QMimeData>
#include <QUuid>
#include <QUrl>
#include <QRegularExpression>
// 条件编译：QWebEngineContextMenuRequest 只在 Qt6 中存在
#ifndef USE_QT5
#include <QWebEngineContextMenuRequest>
#endif
#include <QFileDialog>
#include <QStandardPaths>
#include <cstring>
// 条件编译：根据 Qt 版本包含不同的音频设备头文件
#ifdef USE_QT5
#include <QAudioDeviceInfo>
#include <QAudio>
#else
#include <QMediaDevices>
#include <QAudioDevice>
#endif

#include <dguiapplicationhelper.h>
#include <DSysInfo>
#include <QDebug>

// 获取字号接口
const QString APPEARANCE_SERVICE_V23 = "org.deepin.dde.Appearance1";
const QString APPEARANCE_PATH_V23 = "/org/deepin/dde/Appearance1";
const QString APPEARANCE_INTERFACE_V23 = "org.deepin.dde.Appearance1";

const QString APPEARANCE_SERVICE_V20 = "com.deepin.daemon.Appearance";
const QString APPEARANCE_PATH_V20 = "/com/deepin/daemon/Appearance";
const QString APPEARANCE_INTERFACE_V20 = "com.deepin.daemon.Appearance";

inline bool isV20() { return Dtk::Core::DSysInfo::majorVersion() == "20"; }
const QString DEEPIN_DAEMON_APPEARANCE_SERVICE = isV20() ? APPEARANCE_SERVICE_V20 : APPEARANCE_SERVICE_V23;
const QString DEEPIN_DAEMON_APPEARANCE_PATH = isV20() ? APPEARANCE_PATH_V20 : APPEARANCE_PATH_V23;
const QString DEEPIN_DAEMON_APPEARANCE_INTERFACE = isV20() ? APPEARANCE_INTERFACE_V20 : APPEARANCE_INTERFACE_V23;


DGUI_USE_NAMESPACE

namespace {

constexpr const char *kTiptapVoiceBlockMime = "application/x-deepin-voice-note-voice-block";
constexpr const char *kTiptapTranscriptTextPrefix = "__tiptap_transcript_text:";

bool copyPlainTextToClipboard(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }

    auto *mimeData = new QMimeData;
    mimeData->setText(text);
    QApplication::clipboard()->setMimeData(mimeData);
    return true;
}

bool copyTiptapTranscriptTextToClipboard(const QVariant &menuJson)
{
    const QString value = menuJson.toString();
    if (!value.startsWith(QString::fromLatin1(kTiptapTranscriptTextPrefix))) {
        return false;
    }

    const QString text = value.mid(int(strlen(kTiptapTranscriptTextPrefix)));
    if (!copyPlainTextToClipboard(text)) {
        qCWarning(voiceNoteLog) << "Cannot copy Tiptap transcript: empty text";
        return false;
    }

    qCInfo(voiceNoteLog) << "Tiptap transcript text copied to clipboard, length:" << text.length();
    return true;
}

bool copyTiptapVoiceBlockToClipboard(const QVariant &menuJson)
{
    const QString voiceInfoJson = menuJson.toString();
    if (voiceInfoJson.isEmpty()) {
        qCWarning(voiceNoteLog) << "Cannot copy Tiptap voice block: empty menu json";
        return false;
    }

    QJsonParseError parseError;
    const QJsonObject voiceInfo = QJsonDocument::fromJson(voiceInfoJson.toUtf8(), &parseError).object();
    if (parseError.error != QJsonParseError::NoError
        || voiceInfo.value(QStringLiteral("voiceId")).toString().isEmpty()
        || voiceInfo.value(QStringLiteral("voicePath")).toString().isEmpty()) {
        qCWarning(voiceNoteLog) << "Cannot copy Tiptap voice block: invalid menu json" << parseError.errorString();
        return false;
    }

    auto *mimeData = new QMimeData;
    const QByteArray jsonUtf8 = voiceInfoJson.toUtf8();
    mimeData->setData(kTiptapVoiceBlockMime, jsonUtf8);
    mimeData->setHtml(QStringLiteral("<div data-dvn-voice-block=\"%1\"></div>")
                          .arg(QString::fromLatin1(jsonUtf8.toBase64())));

    const QString title = voiceInfo.value(QStringLiteral("title")).toString();
    mimeData->setText(title.isEmpty() ? QStringLiteral("voice") : title);

    QApplication::clipboard()->setMimeData(mimeData);
    qCInfo(voiceNoteLog) << "Tiptap voice block copied to clipboard, voiceId:"
            << voiceInfo.value(QStringLiteral("voiceId")).toString();
    return true;
}

bool hasTiptapVoiceBlockClipboard()
{
    const QMimeData *mimeData = QApplication::clipboard()->mimeData();
    if (!mimeData) {
        return false;
    }
    if (mimeData->hasFormat(kTiptapVoiceBlockMime)) {
        return true;
    }
    return mimeData->hasHtml() && mimeData->html().contains(QStringLiteral("data-dvn-voice-block"));
}

QString tiptapVoiceBlockClipboardJson()
{
    const QMimeData *mimeData = QApplication::clipboard()->mimeData();
    if (!mimeData) {
        return QString();
    }

    if (mimeData->hasFormat(kTiptapVoiceBlockMime)) {
        return QString::fromUtf8(mimeData->data(kTiptapVoiceBlockMime));
    }

    if (!mimeData->hasHtml()) {
        return QString();
    }

    const QRegularExpression re(QStringLiteral("data-dvn-voice-block=\\\"([^\\\"]+)\\\""));
    const QRegularExpressionMatch match = re.match(mimeData->html());
    if (!match.hasMatch()) {
        return QString();
    }

    return QString::fromUtf8(QByteArray::fromBase64(match.captured(1).toLatin1()));
}

bool pasteTiptapVoiceBlockFromClipboard()
{
    const QString clipboardJson = tiptapVoiceBlockClipboardJson();
    if (clipboardJson.isEmpty()) {
        qCWarning(voiceNoteLog) << "Cannot paste Tiptap voice block: clipboard json is empty";
        return false;
    }

    QJsonParseError parseError;
    QJsonObject voiceInfo = QJsonDocument::fromJson(clipboardJson.toUtf8(), &parseError).object();
    if (parseError.error != QJsonParseError::NoError
        || voiceInfo.value(QStringLiteral("voicePath")).toString().isEmpty()) {
        qCWarning(voiceNoteLog) << "Cannot paste Tiptap voice block: invalid clipboard json" << parseError.errorString();
        return false;
    }

    voiceInfo.insert(QStringLiteral("voiceId"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    voiceInfo.remove(QStringLiteral("text"));
    voiceInfo.insert(QStringLiteral("translateUnfold"), true);

    TiptapChannelBridge::instance()->sendInsertVoiceBlock(
        QString::fromUtf8(QJsonDocument(voiceInfo).toJson(QJsonDocument::Compact)));
    qCInfo(voiceNoteLog) << "Tiptap voice block paste requested from clipboard, voiceId:"
            << voiceInfo.value(QStringLiteral("voiceId")).toString();
    return true;
}

QString normalizePicturePath(const QString &path)
{
    QString localPath = path;
    const QUrl url(path);
    if (url.isLocalFile()) {
        localPath = url.toLocalFile();
    }

    const QString normalized = QDir::cleanPath(QDir::fromNativeSeparators(localPath));
    QString result;
    const QDir appDataDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation));
    const QString appImageRoot = QDir::cleanPath(appDataDir.filePath(QStringLiteral("images")));
    const QString appImageRootWithSep = appImageRoot + QStringLiteral("/");

    if (normalized.startsWith(QStringLiteral("images/"))) {
        result = QDir::cleanPath(appDataDir.filePath(normalized));
    } else {
        if (normalized.startsWith(appImageRootWithSep)) {
            result = normalized;
        } else {
            const QString webImageRoot = QDir::fromNativeSeparators(QStringLiteral(WEB_PATH) + QStringLiteral("/images/"));
            if (normalized.startsWith(webImageRoot)) {
                result = QDir::cleanPath(QDir(appImageRoot).filePath(normalized.mid(webImageRoot.size())));
            }
        }
    }

    if (!result.startsWith(appImageRootWithSep)) {
        return QString();
    }
    return result;
}

}

/*!
 * \class WebEngineHandler
 * \brief 用于 WebEngineView 和 JsContent 交互处理，
 *  部分 C++ 代码与界面交互的功能移至此类处理。
 */

WebEngineHandler::WebEngineHandler(QObject *parent)
    : QObject{parent}
    , m_voicePlayerHandler(new VoicePlayerHandler(this))
    , m_voiceToTextHandler(new VoiceToTextHandler(this))
{
    qCInfo(voiceNoteLog) << "WebEngineHandler constructor called";
    initFontsInformation();
    // 字体服务可能在应用启动阶段尚未就绪。这里先把已取得的系统字体
    // 缓存到 Tiptap 通道，编辑器就绪后会立即补发，避免下拉只剩占位项。
    TiptapChannelBridge::instance()->sendFontList(m_fontList, m_defaultFont);
    connectWebContent();

    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged, this, &WebEngineHandler::onThemeChanged);

    connect(ActionManager::instance(), &ActionManager::actionTriggered, this, &WebEngineHandler::onMenuClicked);

    connect(m_voiceToTextHandler, &VoiceToTextHandler::audioLengthLimit, this, [this]() {
        Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::AsrTimeLimit);
    });
    connect(m_voiceToTextHandler, &VoiceToTextHandler::noNetworkConnection, this, [this]() {
            Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::NoNetwork);
    });
    connect(m_voiceToTextHandler, &VoiceToTextHandler::uosAiUpdateRequired, this, [this]() {
        Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::UpdateUosAi);
    });
    connect(m_voicePlayerHandler, &VoicePlayerHandler::playStatusChanged, this, [=](VoicePlayerHandler::PlayState state){
        if (state == VoicePlayerHandler::PlayState::End) {
            Q_EMIT playingVoice(false);
        } else {
            Q_EMIT playingVoice(true);
        }
    });
    
    // 监听录音状态变化，控制编辑器中语音播放按钮的启用/禁用
    connect(VoiceRecoderHandler::instance(), &VoiceRecoderHandler::recoderStateChange, this, 
            [](VoiceRecoderHandler::RecoderType type) {
        qCInfo(voiceNoteLog) << "WebEngineHandler: Recording state changed to:" << type;
        // 录音中及录音暂停时都禁用播放按钮，只有空闲态恢复。
        bool enablePlayButton = (type == VoiceRecoderHandler::Idle);
        TiptapChannelBridge::instance()->setVoicePlaybackAllowed(enablePlayButton);
        qCInfo(voiceNoteLog) << "WebEngineHandler: Setting voice play button enable to:" << enablePlayButton;
        Q_EMIT JsContent::instance()->callJsSetVoicePlayBtnEnable(enablePlayButton);
    });
    
    qCInfo(voiceNoteLog) << "WebEngineHandler constructor finished";
}

QObject *WebEngineHandler::target() const
{
    // qCInfo(voiceNoteLog) << "Getting target web engine";
    return m_targetWebEngine;
}

void WebEngineHandler::setTarget(QObject *targetWebEngine)
{
    qCInfo(voiceNoteLog) << "Setting target web engine";
    if (targetWebEngine != m_targetWebEngine) {
        qCInfo(voiceNoteLog) << "targetWebEngine is not equal to m_targetWebEngine";
        if (m_targetWebEngine)
            m_targetWebEngine->removeEventFilter(this);
        m_targetWebEngine = targetWebEngine;
        if (m_targetWebEngine)
            m_targetWebEngine->installEventFilter(this);
        Q_EMIT targetChanged();
    }
    qCInfo(voiceNoteLog) << "Target web engine setting finished";
}

QObject *WebEngineHandler::dragFilterTarget() const
{
    return m_dragFilterTarget.data();
}

void WebEngineHandler::setDragFilterTarget(QObject *targetWebEngine)
{
    if (targetWebEngine == m_dragFilterTarget.data())
        return;

    if (m_dragFilterTarget)
        m_dragFilterTarget->removeEventFilter(this);
    m_dragFilterTarget = targetWebEngine;
    if (m_dragFilterTarget)
        m_dragFilterTarget->installEventFilter(this);

    Q_EMIT dragFilterTargetChanged();
}

static bool hasUnsupportedImagePayload(const QMimeData *mimeData)
{
    if (!mimeData || mimeData->hasUrls()) {
        return false;
    }
    const QStringList formats = mimeData->formats();
    for (const QString &format : formats) {
        if (format.compare(QStringLiteral("image/gif"), Qt::CaseInsensitive) == 0
            || format.compare(QStringLiteral("image/webp"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool WebEngineHandler::eventFilter(QObject *watched, QEvent *event)
{
    // target（summernote 视图）与 dragFilterTarget（tiptap 视图）二选一可见，
    // 两个目标共用同一套拖拽拦截逻辑。
    if (watched == m_targetWebEngine || watched == m_dragFilterTarget.data()) {
        switch (event->type()) {
        case QEvent::DragEnter: {
            auto *dropEvent = static_cast<QDropEvent *>(event);
            const QMimeData *mimeData = dropEvent->mimeData();
            m_dragImageCheckUrls = mimeData && mimeData->hasUrls() ? mimeData->urls() : QList<QUrl>();
            m_dragCanInsertImages = !m_dragImageCheckUrls.isEmpty() && VNoteMainManager::instance()->canInsertImages(m_dragImageCheckUrls);
            if (hasUnsupportedImagePayload(mimeData)) {
                dropEvent->setDropAction(Qt::IgnoreAction);
                dropEvent->ignore();
                return true;
            }
            if (!m_dragImageCheckUrls.isEmpty() && !m_dragCanInsertImages) {
                dropEvent->setDropAction(Qt::IgnoreAction);
                dropEvent->ignore();
                // 必须拦截（return true）而不是 break：QML 拖拽投递会先问
                // DropArea（前序子项），被拒后继续问 WebEngineView 自身，
                // 而 QQuickWebEngineView::dragEnterEvent 对 DragEnter 无条件
                // accept 并转发给 Chromium（页面 dragover 一律 preventDefault），
                // break 放行会让不支持格式的拖拽显示绿色"+"光标。
                return true;
            }
            break;
        }
        case QEvent::DragMove: {
            auto *dropEvent = static_cast<QDropEvent *>(event);
            const QMimeData *mimeData = dropEvent->mimeData();
            if (mimeData && mimeData->hasUrls()) {
                const QList<QUrl> urls = mimeData->urls();
                if (urls != m_dragImageCheckUrls) {
                    m_dragImageCheckUrls = urls;
                    m_dragCanInsertImages = VNoteMainManager::instance()->canInsertImages(m_dragImageCheckUrls);
                }
                if (!m_dragCanInsertImages) {
                    dropEvent->setDropAction(Qt::IgnoreAction);
                    dropEvent->ignore();
                    // 同 DragEnter：必须拦截，防止事件落到
                    // QQuickWebEngineView::dragMoveEvent 被 Chromium 接受。
                    return true;
                }
            }
            if (hasUnsupportedImagePayload(mimeData)) {
                dropEvent->setDropAction(Qt::IgnoreAction);
                dropEvent->ignore();
                return true;
            }
            break;
        }
        case QEvent::Drop: {
            auto *dropEvent = static_cast<QDropEvent *>(event);
            const QMimeData *mimeData = dropEvent->mimeData();
            const bool canInsertImages = mimeData && mimeData->hasUrls() && VNoteMainManager::instance()->canInsertImages(mimeData->urls());
            m_dragImageCheckUrls.clear();
            m_dragCanInsertImages = false;
            if ((mimeData && mimeData->hasUrls() && !canInsertImages)
                || hasUnsupportedImagePayload(mimeData)) {
                dropEvent->setDropAction(Qt::IgnoreAction);
                dropEvent->ignore();
                return true;
            }
            break;
        }
        case QEvent::DragLeave:
            m_dragImageCheckUrls.clear();
            m_dragCanInsertImages = false;
            break;
        default:
            break;
        }
    }

    return QObject::eventFilter(watched, event);
}

/**
   @return 通过 WebEngineView (qml) 调用 js 函数 \a function ，
    通过事件循环等待 onCallJsResult() 接收返回值。
 */
QVariant WebEngineHandler::callJsSynchronous(const QString &function)
{
    qCInfo(voiceNoteLog) << "Calling JS function synchronously:" << function;
    if (m_callJsLoop.isRunning()) {
        qCCritical(voiceNoteLog) << "reentrant call js function!";
        return {};
    }

    m_callJsResult.clear();
    if (target()) {
        Q_EMIT requesetCallJsSynchronous(function);
        m_callJsLoop.exec();
    }

    qCInfo(voiceNoteLog) << "JS function call finished";
    return m_callJsResult;
}

/**
   @brief 等待 callJsSynchronous() js 函数调用完成
 */
void WebEngineHandler::onCallJsResult(const QVariant &result)
{
    qCInfo(voiceNoteLog) << "JS call result received";
    m_callJsResult = result;
    m_callJsLoop.exit();
    qCInfo(voiceNoteLog) << "JS call result handling finished";
}

/**
 * @brief 初始化字体列表信息
 */
void WebEngineHandler::initFontsInformation()
{
    qCDebug(voiceNoteLog) << "Initializing fonts information";
    // 初始化字体服务Dus接口
    m_appearanceDBusInterface = new QDBusInterface(DEEPIN_DAEMON_APPEARANCE_SERVICE,
                                                   DEEPIN_DAEMON_APPEARANCE_PATH,
                                                   DEEPIN_DAEMON_APPEARANCE_INTERFACE,
                                                   QDBusConnection::sessionBus());
    if (m_appearanceDBusInterface->isValid()) {
        qCInfo(voiceNoteLog) << "Font service initialized successfully. Service:" << DEEPIN_DAEMON_APPEARANCE_SERVICE 
                << "Path:" << DEEPIN_DAEMON_APPEARANCE_PATH 
                << "Interface:" << DEEPIN_DAEMON_APPEARANCE_INTERFACE;
        
        QString defaultfont = m_appearanceDBusInterface->property("StandardFont").value<QString>();
        // 获取字体列表
        QDBusPendingReply<QString> font = m_appearanceDBusInterface->call("List", "standardfont");

        QJsonArray array = QJsonDocument::fromJson(font.value().toLocal8Bit().data()).array();
        QStringList list;
        for (int i = 0; i != array.size(); i++) {
            list << array.at(i).toString();
        }
        QList<QVariant> arg;
        arg << "standardfont" << list;
        // 获取带翻译的字体列表
        QDBusPendingReply<QString> font1 = m_appearanceDBusInterface->callWithArgumentList(QDBus::AutoDetect, "Show", arg);

        QJsonArray arrayValue = QJsonDocument::fromJson(font1.value().toLocal8Bit().data()).array();

        // 列表格式转换
        for (int i = 0; i != arrayValue.size(); i++) {
            QJsonObject object = arrayValue.at(i).toObject();
            object.insert("type", QJsonValue("standardfont"));
            m_fontList << object["Name"].toString();
            if (defaultfont == object["Id"].toString()) {
                // 根据id 获取带翻译的默认字体
                m_defaultFont = object["Name"].toString();
            }
        }

        qCInfo(voiceNoteLog) << "Default font with translation:" << m_defaultFont;
        // sort for display name
        std::sort(m_fontList.begin(), m_fontList.end(), [=](const QString &obj1, const QString &obj2) {
            QCollator qc;
            return qc.compare(obj1, obj2) < 0;
        });
        qCDebug(voiceNoteLog) << "Font list sorted, total fonts:" << m_fontList.size();
    } else {
        qCWarning(voiceNoteLog) << "Font service initialization failed. Service:" << DEEPIN_DAEMON_APPEARANCE_SERVICE << "not found";
    }

    // 外观服务不可用时仍使用 Qt 的系统字体库兜底。字体名保持系统原值，
    // 不翻译、不改写，确保简中与繁体行为一致且下拉不会为空。
    if (m_fontList.isEmpty()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        m_fontList = QFontDatabase::families();
#else
        m_fontList = QFontDatabase().families();
#endif
        m_fontList.removeAll(QString());
        m_fontList.removeDuplicates();
        if (m_defaultFont.isEmpty()) {
            m_defaultFont = QApplication::font().family();
        }
        std::sort(m_fontList.begin(), m_fontList.end(), [](const QString &left, const QString &right) {
            QCollator collator;
            return collator.compare(left, right) < 0;
        });
    }
    if (m_defaultFont.isEmpty() && !m_fontList.isEmpty()) {
        m_defaultFont = m_fontList.first();
    }
    qCInfo(voiceNoteLog) << "System font list ready, total fonts:" << m_fontList.size()
            << "default font:" << m_defaultFont;
    qCInfo(voiceNoteLog) << "Fonts information initialization finished";
}

/*!
 * \brief 连接 web 内容处理器
 */
void WebEngineHandler::connectWebContent()
{
    qCInfo(voiceNoteLog) << "Connecting web content";
    connect(JsContent::instance(), &JsContent::getfontinfo, this, [this]() {
        Q_EMIT JsContent::instance()->callJsSetFontList(m_fontList, m_defaultFont);
    });

    connect(JsContent::instance(), &JsContent::loadFinsh, this, [this]() {
        Q_EMIT loadRichText();
        onThemeChanged();
    });

    connect(JsContent::instance(), &JsContent::popupMenu, this, &WebEngineHandler::onSaveMenuParam);
    connect(JsContent::instance(), &JsContent::textPaste, this, &WebEngineHandler::onPaste);
    connect(JsContent::instance(), &JsContent::viewPictrue, this, &WebEngineHandler::viewPicture);
    connect(JsContent::instance(), &JsContent::saveAudio, this, &WebEngineHandler::saveAudio);
    connect(JsContent::instance(), &JsContent::createNote, this, &WebEngineHandler::createNote);
    // 字体列表宿主下发：编辑器就绪后把字体列表下发到 Tiptap 工具栏
    connect(TiptapChannelBridge::instance(), &TiptapChannelBridge::editorReady,
            this, [this]() {
                TiptapChannelBridge::instance()->sendFontList(m_fontList, m_defaultFont);
                // 主题信号可能早于 Tiptap QWebChannel 建立而发出；编辑器
                // ready 后主动补发一次，保证首次打开时深浅色样式正确。
                onThemeChanged();
            });
    // --- Tiptap voice 播放/转写通道接线 ---
    connect(TiptapChannelBridge::instance(), &TiptapChannelBridge::voicePlaybackRequested,
            this, [this](const QString &voiceInfoJson, bool isSame) {
        const auto recorderType = VoiceRecoderHandler::instance()->getRecoderType();
        if (recorderType == VoiceRecoderHandler::Recording
                || recorderType == VoiceRecoderHandler::Paused) {
            qCWarning(voiceNoteLog) << "Ignoring voice playback request while recording";
            return;
        }
        m_voicePlayerHandler->playVoice(voiceInfoJson, isSame);
    });
    connect(TiptapChannelBridge::instance(), &TiptapChannelBridge::voicePlaybackStopRequested,
            this, [this]() {
        m_voicePlayerHandler->onStop();
    });
    connect(TiptapChannelBridge::instance(), &TiptapChannelBridge::voicePlaybackSeekRequested,
            this, [this](qint64 ms) {
        m_voicePlayerHandler->setPlayPosition(ms);
    });
    connect(TiptapChannelBridge::instance(), &TiptapChannelBridge::voiceToTextRequested,
            this, [this](const QString &voiceInfoJson) {
        QJsonDocument doc = QJsonDocument::fromJson(voiceInfoJson.toUtf8());
        QJsonObject obj = doc.object();
        auto voiceBlock = QSharedPointer<VNVoiceBlock>::create();
        voiceBlock->voiceId = obj.value(QStringLiteral("voiceId")).toString();
        voiceBlock->voicePath = obj.value(QStringLiteral("voicePath")).toString();
        voiceBlock->voiceSize = static_cast<qint64>(obj.value(QStringLiteral("voiceSize")).toVariant().toLongLong());
        voiceBlock->voiceTitle = obj.value(QStringLiteral("title")).toString();
        // 展开相对路径为绝对路径，ASR D-Bus 服务需要可定位的文件路径
        voiceBlock->voicePath = Utils::makeVoiceAbsolute(voiceBlock->voicePath);
        m_voiceToTextHandler->setAudioToText(voiceBlock);
    });

    // voice 播放信号映射为 voiceId 作用域桥信号
    connect(m_voicePlayerHandler, &VoicePlayerHandler::playStatusChanged, this,
            [this](VoicePlayerHandler::PlayState state) {
        const QString &voiceId = TiptapChannelBridge::instance()->currentVoiceId();
        if (!voiceId.isEmpty()) {
            TiptapChannelBridge::instance()->emitVoicePlaybackStateChanged(voiceId, static_cast<int>(state));
        }
    });
    connect(m_voicePlayerHandler, &VoicePlayerHandler::playPositionChanged, this,
            [this](qint64 ms) {
        const QString &voiceId = TiptapChannelBridge::instance()->currentVoiceId();
        if (!voiceId.isEmpty()) {
            TiptapChannelBridge::instance()->emitVoicePlaybackPositionChanged(voiceId, ms);
        }
    });
    connect(m_voicePlayerHandler, &VoicePlayerHandler::playDurationChanged, this,
            [this](qint64 ms) {
        const QString &voiceId = TiptapChannelBridge::instance()->currentVoiceId();
        if (!voiceId.isEmpty()) {
            TiptapChannelBridge::instance()->emitVoicePlaybackDurationChanged(voiceId, ms);
        }
    });
    connect(m_voicePlayerHandler, &VoicePlayerHandler::voiceFileError, this, [this]() {
        const QString &voiceId = TiptapChannelBridge::instance()->currentVoiceId();
        if (!voiceId.isEmpty()) {
            TiptapChannelBridge::instance()->emitVoiceFileError(voiceId);
        }
    });

    // 转写结果桥接（Tiptap 模式下路由到 TiptapChannelBridge）
    connect(JsContent::instance(), &JsContent::callJsSetVoiceTextByPath,
            this, [this](const QString &voiceId, const QString &text, int asrFlag) {
        if (!TiptapChannelBridge::instance()->tiptapEnabled()) return;
        if (asrFlag == JsContent::AsrFlag::Start) {
            TiptapChannelBridge::instance()->emitVoiceToTextStarted(voiceId);
        } else {
            if (text.isEmpty()) {
                TiptapChannelBridge::instance()->emitVoiceToTextFailed(voiceId);
            } else {
                TiptapChannelBridge::instance()->emitVoiceToTextCompleted(voiceId, text);
            }
        }
    });

    qCInfo(voiceNoteLog) << "Web content connection finished";
}

/*!
 * \brief 处理右键菜单请求 \a request , 完成后抛出 requestShowMenu() 信号
 */
#ifdef USE_QT5
void WebEngineHandler::onContextMenuRequested(QObject *request)
{
    qCInfo(voiceNoteLog) << "Context menu requested";
    // 从 QObject* 中安全地获取属性
    const QPoint pos = request->property("position").toPoint();

    switch (menuType) {
    case VoiceMenu: {
        processVoiceMenuRequest(request);
        break;
    }
    case PictureMenu: {
        // 图片菜单的逻辑很简单，直接弹出
        Q_EMIT requestShowMenu(menuType, pos);
        break;
    }
    case TxtMenu: {
        // 文本菜单的状态已由QML处理，这里调用C++是为了处理未来可能的特殊逻辑
        processTextMenuRequest(request);
        break;
    }
    default:
        break;
    }
    qCInfo(voiceNoteLog) << "Context menu request handling finished";
}
#else
void WebEngineHandler::onContextMenuRequested(QWebEngineContextMenuRequest *request)
{
    qCInfo(voiceNoteLog) << "Context menu requested";
    switch (menuType) {
    case VoiceMenu: {
        processVoiceMenuRequest(request);
    } break;
    case PictureMenu: {
        Q_EMIT requestShowMenu(menuType, request->position());
    } break;
    case TxtMenu: {
        processTextMenuRequest(request);
    } break;
    default:
        break;
    }
    qCInfo(voiceNoteLog) << "Context menu request handling finished";
}
#endif

/**
   @brief 插入音频文件， \a voicePath 为音频文件路径， \a voiceSize 为音频的长度，单位 ms
 */

void WebEngineHandler::onInsertVoiceItem(const QString &voicePath, quint64 voiceSize)
{
    qCDebug(voiceNoteLog) << "Inserting voice item, path:" << voicePath << "size:" << voiceSize << "ms";

    VNVoiceBlock data;
    data.ptrVoice->voiceSize = voiceSize;
    // 存储相对路径：AppData/voicenote/ -> voicenote/...
    data.ptrVoice->voicePath = Utils::makeVoiceRelative(voicePath);
    data.ptrVoice->createTime = QDateTime::currentDateTime();
    data.ptrVoice->voiceTitle = data.ptrVoice->createTime.toString("yyyyMMdd hh.mm.ss");
    // 为新录音生成唯一标识（UUID）
    data.ptrVoice->voiceId = QUuid::createUuid().toString(QUuid::WithoutBraces);

    MetaDataParser parse;
    QVariant value;
    parse.makeMetaData(&data, value);

    // Tiptap 编辑器路径，下发相对 voicePath
    if (TiptapChannelBridge::instance()->tiptapEnabled()) {
        TiptapChannelBridge::instance()->sendInsertVoiceBlock(value.toString());
        return;
    }

    // 关闭应用时，需要同步插入语音并进行后台更新
    if (OpsStateInterface::instance()->isAppQuit()) {
        qCDebug(voiceNoteLog) << "App is quitting, performing synchronous voice insertion";
        callJsSynchronous(QString("insertVoiceItem('%1')").arg(value.toString()));
        return;
    }
    emit JsContent::instance()->callJsInsertVoice(value.toString());
    qCInfo(voiceNoteLog) << "Voice item insertion finished";
}

/**
 * @brief 系统主题发生改变处理
 */
void WebEngineHandler::onThemeChanged()
{
    qCDebug(voiceNoteLog) << "Theme changed, updating UI";
    DGuiApplicationHelper *dAppHelper = DGuiApplicationHelper::instance();
    DPalette dp = dAppHelper->applicationPalette();
    // 获取系统高亮色
    QString activeHightColor = dp.color(DPalette::Active, DPalette::Highlight).name();
    QString disableHightColor = dp.color(DPalette::Disabled, DPalette::Highlight).name();
    // 获取系统主题类型
    DGuiApplicationHelper::ColorType theme = dAppHelper->themeType();

    QString backgroundColor = DGuiApplicationHelper::LightType == theme ? "#FBFCFD" : "#090A17";
    // 现在背景色主要由 qml 组件和 web 前端 css 共同实现，但在 sw 下保留兼容设置
    emit JsContent::instance()->callJsSetTheme(theme, activeHightColor, disableHightColor, backgroundColor);
    // Tiptap 编辑器主题下发（复用取色逻辑，只增一路）
    QString themeStr = (theme == DGuiApplicationHelper::LightType) ? QStringLiteral("light") : QStringLiteral("dark");
    TiptapChannelBridge::instance()->emitThemeProvided(themeStr, activeHightColor, disableHightColor, backgroundColor);
    qCInfo(voiceNoteLog) << "Theme change handling finished";
}

/**
 * @brief 接收 web 弹出菜单类型 \a menuType 及数据 \a json
 */
void WebEngineHandler::onSaveMenuParam(int type, const QVariant &json)
{
    qCInfo(voiceNoteLog) << "Saving menu parameter, type:" << type;
    menuType = static_cast<Menu>(type);
    menuJson = json;
    qCInfo(voiceNoteLog) << "Menu parameter saving finished";
}

/**
   @brief 右键菜单点击时触发，根据不同动作类型 \a kind 执行对应操作
 */
void WebEngineHandler::onMenuClicked(ActionManager::ActionKind kind)
{
    qCInfo(voiceNoteLog) << "Menu clicked, kind:" << kind;
    switch (kind) {
        case ActionManager::VoiceAsSave:
            // 另存语音
            if (!saveMP3()) {
                qCWarning(voiceNoteLog) << "Failed to save MP3";
                Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::SaveFailed);
            }
            break;
        case ActionManager::VoiceToText:
            m_voiceToTextHandler->setAudioToText(m_voiceBlock);
            break;
        case ActionManager::VoiceDelete:
            // 播放中先停止播放再删除语音块
            if (OpsStateInterface::instance()->isPlaying()) {
                JsContent::instance()->jsCallPlayVoiceStop();
            }
            Q_EMIT JsContent::instance()->callJsDeleteSelection();
            break;
        case ActionManager::PictureDelete:
        case ActionManager::TxtDelete:
            // 调用 js 删除选中文本
            Q_EMIT JsContent::instance()->callJsDeleteSelection();
            break;
        case ActionManager::VoiceSelectAll:
        case ActionManager::PictureSelectAll:
        case ActionManager::TxtSelectAll:
            // 调用 js 实现全选，支持 translateText 区域
            Q_EMIT JsContent::instance()->callJsSelectAll();
            break;
        case ActionManager::VoiceCopy:
            if (TiptapChannelBridge::instance()->tiptapEnabled() && copyTiptapVoiceBlockToClipboard(menuJson)) {
                break;
            }
            // 非 Tiptap 模式或复制失败时继续调用 web 端原生复制事件
#ifdef USE_QT5
            Q_EMIT triggerWebAction((int)QWebEnginePage::Copy);
#else
            Q_EMIT triggerWebAction(QWebEnginePage::Copy);
#endif
            break;
        case ActionManager::PictureCopy:
        case ActionManager::TxtCopy:
            if (kind == ActionManager::TxtCopy
                && TiptapChannelBridge::instance()->tiptapEnabled()
                && copyTiptapTranscriptTextToClipboard(menuJson)) {
                break;
            }
            // 直接调用web端的复制事件
#ifdef USE_QT5
            Q_EMIT triggerWebAction((int)QWebEnginePage::Copy);
#else
            Q_EMIT triggerWebAction(QWebEnginePage::Copy);
#endif
            break;
        case ActionManager::VoiceCut:
        case ActionManager::PictureCut:
        case ActionManager::TxtCut:
            // 直接调用web端的剪切事件
#ifdef USE_QT5
            Q_EMIT triggerWebAction((int)QWebEnginePage::Cut);
#else
            Q_EMIT triggerWebAction(QWebEnginePage::Cut);
#endif
            break;
        case ActionManager::VoicePaste:
        case ActionManager::PicturePaste:
        case ActionManager::TxtPaste:
            // 粘贴事件，从剪贴板获取数据
            onPaste(isVoicePaste() || (TiptapChannelBridge::instance()->tiptapEnabled() && hasTiptapVoiceBlockClipboard()));
            break;
        case ActionManager::PictureView: {
            // 查看图片
            const QString normalizedPath = normalizePicturePath(menuJson.toString());
            Q_EMIT viewPicture(normalizedPath);
            break;
        }
        case ActionManager::PictureSaveAs:
            // 另存图片
            savePictureAs();
            break;
        case ActionManager::TxtSpeech: {
#ifdef USE_QT5
            // Qt5 中使用 QAudioDeviceInfo 检查音频输出设备
            QList<QAudioDeviceInfo> outputDevices = QAudioDeviceInfo::availableDevices(QAudio::AudioOutput);
            if (outputDevices.isEmpty()) {
                qCWarning(voiceNoteLog) << "No audio output devices available";
                QString errString = VTextSpeechAndTrManager::instance()->errorString(VTextSpeechAndTrManager::NoOutputDevice);
                if (!errString.isEmpty()) {
                    Q_EMIT popupToast(errString, VTextSpeechAndTrManager::NoOutputDevice);
                }
                break;
            }
#else
            QList<QAudioDevice> outputDevices = QMediaDevices::audioOutputs();
            if (outputDevices.isEmpty()) {
                qCWarning(voiceNoteLog) << "No audio output devices available";
                QString errString = VTextSpeechAndTrManager::instance()->errorString(VTextSpeechAndTrManager::NoOutputDevice);
                if (!errString.isEmpty()) {
                    Q_EMIT popupToast(errString, VTextSpeechAndTrManager::NoOutputDevice);
                }
                break;
            }
#endif
            auto status = VTextSpeechAndTrManager::instance()->onTextToSpeech();
            if (VTextSpeechAndTrManager::Success != status) {
                qCWarning(voiceNoteLog) << "Text to speech failed with status:" << status;
                QString errString = VTextSpeechAndTrManager::instance()->errorString(status);
                if (!errString.isEmpty()) {
                    Q_EMIT popupToast(errString, status);
                }
            }
            break;
        }
        case ActionManager::TxtStopreading: {
            auto status = VTextSpeechAndTrManager::instance()->onStopTextToSpeech();
            if (VTextSpeechAndTrManager::Success != status) {
                QString errString = VTextSpeechAndTrManager::instance()->errorString(status);
                if (!errString.isEmpty()) {
                    Q_EMIT popupToast(errString, status);
                }
            }
            break;
        }
        case ActionManager::TxtDictation: {
            auto status = VTextSpeechAndTrManager::instance()->onSpeechToText();
            if (VTextSpeechAndTrManager::Success != status) {
                if (VTextSpeechAndTrManager::instance()->isUosAiUpdateRequired(status)) {
                    Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::UpdateUosAi);
                    break;
                }

                QString errString = VTextSpeechAndTrManager::instance()->errorString(status);
                if (!errString.isEmpty()) {
                    Q_EMIT popupToast(errString, status);
                }
            }
            break;
        }
        // case ActionManager::TxtTranslate:
        //     VTextSpeechAndTrManager::onTextTranslate();
        //     break;
        default:
            break;
    }
    qCInfo(voiceNoteLog) << "Menu click handling finished";
}

/**
   @brief 拷贝剪贴内容，\a isVoice 标识音频数据，仅在语音记事本内使用，因此使用js前端的拷贝
    处理，其他类型(图片/文本)可通过剪贴版导入。
 */
void WebEngineHandler::onPaste(bool isVoice)
{
    qCDebug(voiceNoteLog) << "Paste operation requested, isVoice:" << isVoice;
    if (TiptapChannelBridge::instance()->tiptapEnabled() && hasTiptapVoiceBlockClipboard()) {
        if (pasteTiptapVoiceBlockFromClipboard()) {
            qCInfo(voiceNoteLog) << "Tiptap voice block paste handled directly";
            return;
        }
    }

    if (isVoice) {
        qCInfo(voiceNoteLog) << "Paste operation requested, isVoice is true";
#ifdef USE_QT5
        Q_EMIT triggerWebAction((int)QWebEnginePage::Paste);
#else
        Q_EMIT triggerWebAction(QWebEnginePage::Paste);
#endif
        return;
    }

    // 获取剪贴板信息
    QClipboard *clipboard = QApplication::clipboard();
    const QMimeData *mimeData = clipboard->mimeData();

    // Tiptap 不使用 JsContent 的 Summernote 插入信号。文件图片通过
    // VNoteMainManager 复用 Tiptap 图片下发链路；位图剪贴板则编码为
    // data URL，交给 TiptapChannelBridge::jsPasteImage 统一落盘。
    if (TiptapChannelBridge::instance()->tiptapEnabled() && mimeData) {
        if (hasUnsupportedImagePayload(mimeData)) {
            qCWarning(voiceNoteLog) << "Tiptap paste: unsupported image payload rejected";
            return;
        }
        if (mimeData->hasUrls()) {
            qCInfo(voiceNoteLog) << "Tiptap paste: mimeData has urls";
            VNoteMainManager::instance()->insertImages(mimeData->urls());
            return;
        }
        if (mimeData->hasImage()) {
            const QImage image = qvariant_cast<QImage>(mimeData->imageData());
            if (!image.isNull()) {
                QByteArray imageBytes;
                QBuffer buffer(&imageBytes);
                if (buffer.open(QIODevice::WriteOnly) && image.save(&buffer, "PNG")) {
                    const QString dataUrl = QStringLiteral("data:image/png;base64,")
                            + QString::fromLatin1(imageBytes.toBase64());
                    TiptapChannelBridge::instance()->jsPasteImage(dataUrl);
                    qCInfo(voiceNoteLog) << "Tiptap paste: clipboard image routed to Tiptap";
                    return;
                }
            }
            qCWarning(voiceNoteLog) << "Tiptap paste: clipboard image is invalid";
            return;
        }
    }

    // Summernote 路径：存在文件 URL 或位图时由 JsContent 负责落盘。
    if (hasUnsupportedImagePayload(mimeData)) {
        qCWarning(voiceNoteLog) << "Summernote paste: unsupported image payload rejected";
        return;
    }
    if (mimeData && mimeData->hasUrls()) {
        qCInfo(voiceNoteLog) << "mimeData has urls";
        QStringList paths;
        for (const auto &url : mimeData->urls()) {
            paths.push_back(url.path());
        }
        qCDebug(voiceNoteLog) << "Pasting URLs:" << paths;
        JsContent::instance()->insertImages(paths);
    } else if (mimeData && mimeData->hasImage()) {
        qCDebug(voiceNoteLog) << "Pasting image from clipboard";
        JsContent::instance()->insertImages(qvariant_cast<QImage>(mimeData->imageData()));
    } else {
        // 无图片文件，直接调用web端的粘贴事件
        qCDebug(voiceNoteLog) << "Pasting text content";
#ifdef USE_QT5
        Q_EMIT triggerWebAction((int)QWebEnginePage::Paste);
#else
        Q_EMIT triggerWebAction(QWebEnginePage::Paste);
#endif
    }
    qCInfo(voiceNoteLog) << "Paste operation finished";
}

/*!
 * \brief 处理语音菜单请求 \a request
 */
#ifdef USE_QT5
void WebEngineHandler::processVoiceMenuRequest(QObject *request)
{
    qCInfo(voiceNoteLog) << "Processing voice menu request";
    m_voiceBlock.reset(new VNVoiceBlock);
    MetaDataParser dataParser;
    // 解析json数据
    if (!dataParser.parse(menuJson, m_voiceBlock.get())) {
        return;
    }

    // 展开相对路径为绝对路径，避免误判
    if (m_voiceBlock && !m_voiceBlock->voicePath.isEmpty()) {
        m_voiceBlock->voicePath = Utils::makeVoiceAbsolute(m_voiceBlock->voicePath);
    }

    // 语音文件不存在使用弹出提示
    if (!QFile::exists(m_voiceBlock->voicePath)) {
        // 异步操作，防止阻塞前端事件
        QTimer::singleShot(0, this, [this] {
            Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::VoicePathNoAvail);
            // Tiptap 模式下不走 Summernote JS 删除路径
            if (!TiptapChannelBridge::instance()->tiptapEnabled()) {
                Q_EMIT JsContent::instance()->callJsDeleteSelection();
            }
        });
        return;
    }

    // 如果当前有语音处于转换状态就将语音转文字选项置灰 (此逻辑已移至QML onAboutToShow，此处为兜底)
    ActionManager::instance()->enableAction(ActionManager::VoiceToText, !OpsStateInterface::instance()->isVoice2Text());
    // 请求界面弹出右键菜单
    const QPoint pos = request->property("position").toPoint();
    Q_EMIT requestShowMenu(VoiceMenu, pos);
    qCInfo(voiceNoteLog) << "Voice menu request processing finished";
}
#else
void WebEngineHandler::processVoiceMenuRequest(QWebEngineContextMenuRequest *request)
{
    qCInfo(voiceNoteLog) << "Processing voice menu request";
    m_voiceBlock.reset(new VNVoiceBlock);
    MetaDataParser dataParser;
    // 解析json数据
    if (!dataParser.parse(menuJson, m_voiceBlock.get())) {
        qCInfo(voiceNoteLog) << "Failed to parse menu json";
        return;
    }

    // 展开相对路径为绝对路径，避免误判
    if (m_voiceBlock && !m_voiceBlock->voicePath.isEmpty()) {
        m_voiceBlock->voicePath = Utils::makeVoiceAbsolute(m_voiceBlock->voicePath);
    }

    // 语音文件不存在使用弹出提示
    if (!QFile::exists(m_voiceBlock->voicePath)) {
        qCInfo(voiceNoteLog) << "Voice file does not exist";
        // 异步操作，防止阻塞前端事件
        QTimer::singleShot(0, this, [this] {
            Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::VoicePathNoAvail);
            // Tiptap 模式下不走 Summernote JS 删除路径
            if (!TiptapChannelBridge::instance()->tiptapEnabled()) {
                Q_EMIT JsContent::instance()->callJsDeleteSelection();
            }
        });
        return;
    }

    // 如果当前有语音处于转换状态就将语音转文字选项置灰
    ActionManager::instance()->enableAction(ActionManager::VoiceToText, !OpsStateInterface::instance()->isVoice2Text());
    // 请求界面弹出右键菜单
    Q_EMIT requestShowMenu(VoiceMenu, request->position());
    qCInfo(voiceNoteLog) << "Voice menu request processing finished";
}
#endif

/*!
 * \brief 处理文本菜单请求 \a request
 */
#ifdef USE_QT5
void WebEngineHandler::processTextMenuRequest(QObject *request)
{
    qCInfo(voiceNoteLog) << "Processing text menu request";
    // 此处的逻辑是"兜底"，主要逻辑已由QML实现，以确保在所有情况下状态正确
    const int intFlags = request->property("editFlags").toInt();
    auto flags = static_cast<QWebEngineContextMenuData::EditFlags>(intFlags);

    ActionManager::instance()->resetCtxMenu(ActionManager::MenuType::TxtCtxMenu, false); // 重置菜单选项

    ActionManager::instance()->visibleAction(ActionManager::TxtStopreading, false);

    // 设置普通菜单项状态
    if (flags.testFlag(QWebEngineContextMenuData::CanSelectAll)) {
        qCInfo(voiceNoteLog) << "flags has CanSelectAll";
        ActionManager::instance()->enableAction(ActionManager::TxtSelectAll, true);
    }
    if (flags.testFlag(QWebEngineContextMenuData::CanCopy)) {
        qCInfo(voiceNoteLog) << "flags has CanCopy";
        ActionManager::instance()->enableAction(ActionManager::TxtCopy, true);
        ActionManager::instance()->enableAction(ActionManager::TxtSpeech, true);
    }
    if (flags.testFlag(QWebEngineContextMenuData::CanCut)) {
        qCInfo(voiceNoteLog) << "flags has CanCut";
        ActionManager::instance()->enableAction(ActionManager::TxtCut, true);
    }
    if (flags.testFlag(QWebEngineContextMenuData::CanDelete)) {
        qCInfo(voiceNoteLog) << "flags has CanDelete";
        ActionManager::instance()->enableAction(ActionManager::TxtDelete, true);
    }
    if (flags.testFlag(QWebEngineContextMenuData::CanPaste)) {
        qCInfo(voiceNoteLog) << "flags has CanPaste";
        ActionManager::instance()->enableAction(ActionManager::TxtPaste, true);
    }
    const bool textEditable = request->property("isContentEditable").toBool();
    ActionManager::instance()->enableAction(ActionManager::TxtDictation,
            textEditable && !OpsStateInterface::instance()->isVoice2Text());

    const QPoint pos = request->property("position").toPoint();
    Q_EMIT requestShowMenu(TxtMenu, pos);
    qCInfo(voiceNoteLog) << "Text menu request processing finished";
}
#else
void WebEngineHandler::processTextMenuRequest(QWebEngineContextMenuRequest *request)
{
    qCInfo(voiceNoteLog) << "Processing text menu request";
    ActionManager::instance()->resetCtxMenu(ActionManager::MenuType::TxtCtxMenu, false); // 重置菜单选项

    // TASK-37707: Disable now
    ActionManager::instance()->visibleAction(ActionManager::TxtStopreading, false);

    auto flags = request->editFlags();

    // 设置普通菜单项状态
    // 可全选
    if (flags.testFlag(QWebEngineContextMenuRequest::CanSelectAll)) {
        qCInfo(voiceNoteLog) << "flags has CanSelectAll";
        ActionManager::instance()->enableAction(ActionManager::TxtSelectAll, true);
    }
    // 可复制
    if (flags.testFlag(QWebEngineContextMenuRequest::CanCopy)) {
        qCInfo(voiceNoteLog) << "flags has CanCopy";
        ActionManager::instance()->enableAction(ActionManager::TxtCopy, true);
        ActionManager::instance()->enableAction(ActionManager::TxtSpeech, true);
    }
    // 可剪切
    if (flags.testFlag(QWebEngineContextMenuRequest::CanCut)) {
        qCInfo(voiceNoteLog) << "flags has CanCut";
        ActionManager::instance()->enableAction(ActionManager::TxtCut, true);
    }
    // 可删除
    if (flags.testFlag(QWebEngineContextMenuRequest::CanDelete)) {
        qCInfo(voiceNoteLog) << "flags has CanDelete";
        ActionManager::instance()->enableAction(ActionManager::TxtDelete, true);
    }
    // 可粘贴
    if (flags.testFlag(QWebEngineContextMenuRequest::CanPaste)) {
        qCInfo(voiceNoteLog) << "flags has CanPaste";
        ActionManager::instance()->enableAction(ActionManager::TxtPaste, true);
    }
    ActionManager::instance()->enableAction(ActionManager::TxtDictation,
            request->isContentEditable() && !OpsStateInterface::instance()->isVoice2Text());

    // 请求界面弹出右键菜单
    Q_EMIT requestShowMenu(TxtMenu, request->position());
    qCInfo(voiceNoteLog) << "Text menu request processing finished";
}
#endif

/*!
 * \brief 处理图片菜单请求
 */
#ifdef USE_QT5
// Qt5 下图片菜单直接由 onContextMenuRequested 发出信号，无需单独的 process 函数
#else
void WebEngineHandler::processPictureMenuRequest(QWebEngineContextMenuRequest *request)
{
    qCInfo(voiceNoteLog) << "Processing picture menu request";
    ActionManager::instance()->resetCtxMenu(ActionManager::MenuType::PictureCtxMenu, true);

    auto flags = request->editFlags();

    // 设置普通菜单项状态
    // 可全选
    if (flags.testFlag(QWebEngineContextMenuRequest::CanSelectAll)) {
        qCInfo(voiceNoteLog) << "flags has CanSelectAll";
        ActionManager::instance()->enableAction(ActionManager::PictureSelectAll, true);
    }
    // 可复制
    if (flags.testFlag(QWebEngineContextMenuRequest::CanCopy)) {
        qCInfo(voiceNoteLog) << "flags has CanCopy";
        ActionManager::instance()->enableAction(ActionManager::PictureCopy, true);
    }
    // 可剪切
    if (flags.testFlag(QWebEngineContextMenuRequest::CanCut)) {
        qCInfo(voiceNoteLog) << "flags has CanCut";
        ActionManager::instance()->enableAction(ActionManager::PictureCut, true);
    }
    // 可删除
    if (flags.testFlag(QWebEngineContextMenuRequest::CanDelete)) {
        qCInfo(voiceNoteLog) << "flags has CanDelete";
        ActionManager::instance()->enableAction(ActionManager::PictureDelete, true);
    }
    // 可粘贴
    if (flags.testFlag(QWebEngineContextMenuRequest::CanPaste)) {
        qCInfo(voiceNoteLog) << "flags has CanPaste";
        ActionManager::instance()->enableAction(ActionManager::PicturePaste, true);
    }

    Q_EMIT requestShowMenu(PictureMenu, request->position());
    qCInfo(voiceNoteLog) << "Picture menu request processing finished";
}
#endif

/**
   @return 返回当前拷贝数据是否包含录音
 */
bool WebEngineHandler::isVoicePaste()
{
    qCInfo(voiceNoteLog) << "Checking if voice paste";
    // 调用web前端接口
    return callJsSynchronous("returnCopyFlag()").toBool();
}

bool WebEngineHandler::saveMP3()
{
    qCInfo(voiceNoteLog) << "Saving MP3";
    if (!m_voiceBlock) {
        qCWarning(voiceNoteLog) << "No voice block available for saving";
        return false;
    }
    
    QString savedPath = setting::instance()->getOption(VNOTE_EXPORT_TEXT_PATH_KEY).toString();
    QString defaultDir;
    if (!savedPath.isEmpty()) {
        qCInfo(voiceNoteLog) << "savedPath is not empty";
        defaultDir = savedPath;
    } else {
        qCInfo(voiceNoteLog) << "savedPath is empty";
        defaultDir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    }
    
    QString defaultName = defaultDir + "/" + m_voiceBlock.get()->voiceTitle + ".mp3";
    qCDebug(voiceNoteLog) << "Saving MP3 with default name:" << defaultName;
    QString fileName = QFileDialog::getSaveFileName(0, tr("save as MP3"), defaultName, "*.mp3");
    if (!fileName.isEmpty()) {
        qCInfo(voiceNoteLog) << "fileName is not empty";
        QFileInfo fileInfo(fileName);
        QDir dir = fileInfo.absoluteDir();
        if (!dir.exists()) {
            qCWarning(voiceNoteLog) << "Target directory does not exist:" << dir.path();
            return false;
        }
        
        setting::instance()->setOption(VNOTE_EXPORT_TEXT_PATH_KEY, dir.path());
        qCDebug(voiceNoteLog) << "Saved unified export path to settings:" << dir.path();
        
        // 如果目标文件已存在，先删除它（因为 QFile::copy 不会覆盖已存在的文件）
        // 用户已经在 getSaveFileName 对话框中确认覆盖
        if (QFile::exists(fileName)) {
            qCDebug(voiceNoteLog) << "Target file exists, removing it before copy:" << fileName;
            if (!QFile::remove(fileName)) {
                qCWarning(voiceNoteLog) << "Failed to remove existing file:" << fileName;
                return false;
            }
        }
        
        QFile tmpFile(m_voiceBlock.get()->voicePath);
        bool copyResult = tmpFile.copy(fileName);
        if (!copyResult) {
            qCWarning(voiceNoteLog) << "Failed to copy voice file from:" << m_voiceBlock.get()->voicePath << "to:" << fileName;
        }
        return copyResult;
    }
    qCInfo(voiceNoteLog) << "MP3 saving finished, result is true";
    return true;
}

void WebEngineHandler::savePictureAs()
{
    qCInfo(voiceNoteLog) << "Saving picture as";
    // web端图片src为相对/web路径，需先解析为磁盘真实路径，否则复制失败
    QString originalPath = normalizePicturePath(menuJson.toString());
    if (originalPath.isEmpty()) {
        // 路径无法解析，提示保存失败，避免执行注定失败的复制
        qCWarning(voiceNoteLog) << "Failed to normalize picture path:" << menuJson.toString();
        Q_EMIT requestMessageDialog(VNoteMessageDialogHandler::SaveFailed);
        return;
    }
    saveAsFile(originalPath, QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), "image");
    qCInfo(voiceNoteLog) << "Picture saving finished";
}

QString WebEngineHandler::saveAsFile(const QString &originalPath, QString dirPath, const QString &defalutName)
{
    // 存储文件夹默认为桌面
    qCDebug(voiceNoteLog) << "Saving file, original path:" << originalPath << "default name:" << defalutName;
    if (dirPath.isEmpty()) {
        qCInfo(voiceNoteLog) << "dirPath is empty";
        dirPath = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    }

    QFileInfo fileInfo(originalPath);
    QString filter = "*." + fileInfo.suffix();
    QString baseName = defalutName.isEmpty() ? fileInfo.baseName() : defalutName;
    QString dir = QString("%1/%2").arg(dirPath).arg(baseName + "." + fileInfo.suffix());
    // 获取需要保存的文件位置，默认路径为用户图片文件夹，默认文件名为原文件名
    QString newPath = QFileDialog::getSaveFileName(0, "", dir, filter);
    if (newPath.isEmpty()) {
        qCDebug(voiceNoteLog) << "Save operation cancelled by user";
        return "";
    }
    // 添加文件后缀
    if (!newPath.endsWith(fileInfo.suffix())) {
        qCInfo(voiceNoteLog) << "newPath does not end with fileInfo.suffix";
        newPath += ("." + fileInfo.suffix());
    }

    QFileInfo info(newPath);
    if (!QFileInfo(info.dir().path()).isWritable()) {
        qCWarning(voiceNoteLog) << "No write permission for directory:" << info.dir().path();
        emit requestMessageDialog(VNoteMessageDialogHandler::NoPermission);
        return "";
    }
    if (info.exists()) {
        qCInfo(voiceNoteLog) << "File already exists";
        // 文件已存在，删除原文件
        if (!info.isWritable()) {
            qCWarning(voiceNoteLog) << "No write permission for file:" << newPath;
            emit requestMessageDialog(VNoteMessageDialogHandler::NoPermission);
            return "";
        }
        QFile::remove(newPath);
    }

    // 复制文件
    if (!QFile::copy(originalPath, newPath)) {
        qCCritical(voiceNoteLog) << "File copy failed from:" << originalPath << "to:" << newPath;
        emit requestMessageDialog(VNoteMessageDialogHandler::SaveFailed);
        return "";
    }
    qCInfo(voiceNoteLog) << "File saved successfully to:" << newPath;
    return newPath;
}
