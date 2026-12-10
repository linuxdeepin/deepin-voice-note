// Copyright (C) 2019 - 2026 UnionTech Software Technology Co.,Ltd.
// SPDX-FileCopyrightText: 2023-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "webrichtexteditor.h"
#include "common/jscontent.h"
#include "common/actionmanager.h"
#include "common/vnoteitem.h"
#include "common/metadataparser.h"
#include "common/vtextspeechandtrmanager.h"
#include "dialog/imageviewerdialog.h"
#include "common/setting.h"
#include "task/exportnoteworker.h"
#include "dialog/vnotemessagedialog.h"

#include "db/vnoteitemoper.h"

#include <DFileDialog>
#include <DGuiApplicationHelper>

#include <QClipboard>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QWebEngineContextMenuData>
#include <QApplication>
#include <QStandardPaths>
#include <QThreadPool>

static const char webPage[] = WEB_PATH "/index.html";

// 悬浮工具栏(气泡工具栏)高度，与前端 assets/web/index.js 中 airPopoverHeight 保持一致
static const int kAirPopoverHeight = 44;
// 字体下拉栏最大高度：字体名 .dropdown-fontname 限制为 300px；字号共 9 项(9*34+内边距)约 316px
// 参见 assets/web/css/bootstrapCssReset.css
static const int kFontDropdownMaxHeight = 320;

WebRichTextEditor::WebRichTextEditor(QWidget *parent)
    : QWebEngineView(parent)
{
    qDebug() << "Initializing the rich text editor...";
    qDebug() << "Initializing font information...";
    initFontsInformation();
    qDebug() << "Initializing the Rich Text page...";
    initWebView();
    qDebug() << "Initializing the right-click menu...";
    initRightMenu();
    qDebug() << "Initializing the timing updater...";
    initUpdateTimer();
    qDebug() << "The rich text editor has been initialized";
}

WebRichTextEditor::~WebRichTextEditor()
{
    if (imgView != nullptr) {
        delete imgView;
    }
}

void WebRichTextEditor::initWebView()
{
    QWebChannel *channel = new QWebChannel(this);
    JsContent *content = JsContent::instance();
    channel->registerObject("webobj", content);
    page()->setWebChannel(channel);
    QFileInfo info(webPage);
    //printf("%s \n", webPage);
    load(QUrl::fromLocalFile(info.absoluteFilePath()));
    page()->setBackgroundColor(DGuiApplicationHelper::instance()->applicationPalette().base().color());

    connect(content, &JsContent::textChange, this, &WebRichTextEditor::onTextChange);
    connect(content, &JsContent::setDataFinsh, this, &WebRichTextEditor::onSetDataFinsh);
    connect(content, &JsContent::popupMenu, this, &WebRichTextEditor::saveMenuParam);
    connect(content, &JsContent::textPaste, this, &WebRichTextEditor::onPaste);
    connect(content, &JsContent::loadFinsh, this, &WebRichTextEditor::onThemeChanged);
    connect(content, &JsContent::loadFinsh, this, &WebRichTextEditor::onLoadFinsh);
    connect(content, &JsContent::viewPictrue, this, &WebRichTextEditor::viewPicture);
    connect(DGuiApplicationHelper::instance(), &DGuiApplicationHelper::themeTypeChanged,
            this, &WebRichTextEditor::onThemeChanged);

    connect(content, &JsContent::getfontinfo, this, &WebRichTextEditor::onSetFontListInfo);

    if (nullptr != focusProxy()) {
        focusProxy()->installEventFilter(this);
    }
    qApp->installEventFilter(this);
}

void WebRichTextEditor::initFontsInformation()
{
    // 初始化字体服务Dus接口
    m_appearanceDBusInterface = new QDBusInterface(DEEPIN_DAEMON_APPEARANCE_SERVICE,
                                                   DEEPIN_DAEMON_APPEARANCE_PATH,
                                                   DEEPIN_DAEMON_APPEARANCE_INTERFACE,
                                                   QDBusConnection::sessionBus());
    if (m_appearanceDBusInterface->isValid()) {
        qInfo() << "字体服务初始化成功！字体服务： " << DEEPIN_DAEMON_APPEARANCE_SERVICE << " 地址：" << DEEPIN_DAEMON_APPEARANCE_PATH << " 接口：" << DEEPIN_DAEMON_APPEARANCE_INTERFACE;
        //获取默认字体
        QString defaultfont = m_appearanceDBusInterface->property("StandardFont").value<QString>();
        //qInfo() << "默认字体: " << defaultfont;
        //获取字体列表
        QDBusPendingReply<QString> font = m_appearanceDBusInterface->call("List", "standardfont");
        //qInfo() << "字体列表 font: " << font;

        QJsonArray array = QJsonDocument::fromJson(font.value().toLocal8Bit().data()).array();
        QStringList list;
        for (int i = 0; i != array.size(); i++) {
            list << array.at(i).toString();
        }
        //qInfo() << "字体列表: " << list;

        QList<QVariant> arg;
        arg << "standardfont"
            << list;
        //获取带翻译的字体列表
        QDBusPendingReply<QString> font1 = m_appearanceDBusInterface->callWithArgumentList(QDBus::AutoDetect,"Show", arg);

        QJsonArray arrayValue = QJsonDocument::fromJson(font1.value().toLocal8Bit().data()).array();
        //qInfo() << "带翻译的字体列表: " << arrayValue;
        //列表格式转换
        for (int i = 0; i != arrayValue.size(); i++) {
            QJsonObject object = arrayValue.at(i).toObject();
            object.insert("type", QJsonValue("standardfont"));
            m_fontList << object["Name"].toString();
            if (defaultfont == object["Id"].toString()) {
                //根据id 获取带翻译的默认字体
                m_FontDefault = object["Name"].toString();
            }
        }
        //qInfo() << "m_fontList: " << m_fontList;
        //qInfo() << "m_FontDefault: " << m_FontDefault;

        qInfo() << "带翻译的默认字体: " << m_FontDefault;
        // sort for display name
        std::sort(m_fontList.begin(), m_fontList.end(), [ = ](const QString & obj1, const QString & obj2) {
            QCollator qc;
            return qc.compare(obj1, obj2) < 0;
        });
    } else {
        qWarning() << "初始化失败！字体服务 (" << DEEPIN_DAEMON_APPEARANCE_SERVICE << ") 不存在";
    }
}

void WebRichTextEditor::onSetFontListInfo()
{
    Q_EMIT JsContent::instance()->callJsSetFontList(m_fontList, m_FontDefault);
}

void WebRichTextEditor::initRightMenu()
{
    m_pictureRightMenu = ActionManager::Instance()->pictureContextMenu();
    m_voiceRightMenu = ActionManager::Instance()->voiceContextMenu();
    m_txtRightMenu = ActionManager::Instance()->txtContextMenu();
    connect(m_pictureRightMenu, &DMenu::triggered,
            this, &WebRichTextEditor::onMenuActionClicked);
    connect(m_voiceRightMenu, &DMenu::triggered,
            this, &WebRichTextEditor::onMenuActionClicked);
    connect(m_txtRightMenu, &DMenu::triggered,
            this, &WebRichTextEditor::onMenuActionClicked);
    //文本右键菜单隐藏隐藏编辑工具栏
    connect(m_txtRightMenu, &DMenu::aboutToHide, this, &WebRichTextEditor::onHideEditToolbar);
}

void WebRichTextEditor::initUpdateTimer()
{
    m_updateTimer = new QTimer(this);
    m_updateTimer->setInterval(1000);
    connect(m_updateTimer, &QTimer::timeout, this, &WebRichTextEditor::updateNote);
}

void WebRichTextEditor::initData(VNoteItem *data, const QString &reg, bool focus)
{
    //重置鼠标点击位置
    m_mouseClickPos = QPoint(-1, -1);
    m_setFocus = focus;
    //富文本设置异步操作，解决笔记列表不实时刷新
    QTimer::singleShot(0, this, [ = ] {
        setData(data, reg);
    });
}

void WebRichTextEditor::insertVoiceItem(const QString &voicePath, qint64 voiceSize)
{
    VNVoiceBlock data;
    data.ptrVoice->voiceSize = voiceSize;
    data.ptrVoice->voicePath = voicePath;
    data.ptrVoice->createTime = QDateTime::currentDateTime();
    data.ptrVoice->voiceTitle = data.ptrVoice->createTime.toString("yyyyMMdd hh.mm.ss");

    MetaDataParser parse;
    QVariant value;
    parse.makeMetaData(&data, value);
    this->setFocus();
    //关闭应用时，需要同步插入语音并进行后台更新
    if (OpsStateInterface::instance()->isAppQuit()) {
        JsContent::instance()->callJsSynchronous(page(), QString("insertVoiceItem('%1')").arg(value.toString()));
        m_textChange = true;
        update();
        return;
    }
    emit JsContent::instance()->callJsInsertVoice(value.toString());
}

void WebRichTextEditor::updateNote()
{
    if (m_noteData) {
        if (m_textChange) {
            QVariant result = JsContent::instance()->callJsSynchronous(page(), QString("getHtml()"));
            if (result.isValid()) {
                m_noteData->htmlCode = result.toString();
                VNoteItemOper noteOps(m_noteData);
                if (!noteOps.updateNote()) {
                    qInfo() << "Save note error";
                }
            }
            m_textChange = false;
        }
    }
}

void WebRichTextEditor::searchText(const QString &searchKey)
{
    findText(searchKey, QWebEnginePage::FindFlags(), [ = ](const bool & result) {
        if (result == false) {
            emit currentSearchEmpty();
        }
    });
}

void WebRichTextEditor::unboundCurrentNoteData()
{
    //停止更新定时器
    m_updateTimer->stop();
    //手动更新
    updateNote();
    //绑定数据设置为空
    m_noteData = nullptr;
}

void WebRichTextEditor::onTextChange()
{
    if (!m_textChange) {
        m_textChange = true;
        //更新修改时间
        if (nullptr != m_noteData) {
            m_noteData->modifyTime = QDateTime::currentDateTime();
            emit contentChanged();
        }
    }
}

void WebRichTextEditor::saveMenuParam(int type, const QVariant &json)
{
    m_menuType = static_cast<Menu>(type);
    m_menuJson = json;
}

void WebRichTextEditor::onSetDataFinsh()
{
    //清除选中
    page()->triggerAction(QWebEnginePage::Unselect);
    //数据加载完成,需要设置焦点时需要先清除焦点再重新设置，解决编辑器无光标问题
    if (m_setFocus) {
        clearFocus();
        setFocus();
    }
    //只有编辑区内容加载完成才能搜索
    if (!m_searchKey.isEmpty()) {
        findText(m_searchKey);
    }
}

void WebRichTextEditor::showTxtMenu(const QPoint &pos)
{
    ActionManager::Instance()->resetCtxMenu(ActionManager::MenuType::TxtCtxMenu, false); //重置菜单选项
    bool isAlSrvAvailabel = OpsStateInterface::instance()->isAiSrvExist(); //获取语音服务是否可用
    bool TTSisWorking = VTextSpeechAndTrManager::instance()->isTextToSpeechInWorking(); //获取语音服务是否正在朗读
    //设置语音服务选项状态
    if (isAlSrvAvailabel) {
        // 显示"语音朗读"选项
        ActionManager::Instance()->visibleAction(ActionManager::TxtSpeech, true);
    }
    //获取web端编辑标志
    QWebEngineContextMenuData::EditFlags flags = page()->contextMenuData().editFlags();
    //设置普通菜单项状态
    //可全选
    if (flags.testFlag(QWebEngineContextMenuData::CanSelectAll)) {
        ActionManager::Instance()->enableAction(ActionManager::TxtSelectAll, true);
    }
    //可复制
    if (flags.testFlag(QWebEngineContextMenuData::CanCopy)) {
        ActionManager::Instance()->enableAction(ActionManager::TxtCopy, true);
        if (isAlSrvAvailabel) {
            // 无论是否在朗读中，都启用语音朗读功能
            ActionManager::Instance()->enableAction(ActionManager::TxtSpeech, true);
        }
    }
    //可剪切
    if (flags.testFlag(QWebEngineContextMenuData::CanCut)) {
        ActionManager::Instance()->enableAction(ActionManager::TxtCut, true);
    }
    //可删除
    if (flags.testFlag(QWebEngineContextMenuData::CanDelete)) {
        ActionManager::Instance()->enableAction(ActionManager::TxtDelete, true);
    }
    //可粘贴
    if (flags.testFlag(QWebEngineContextMenuData::CanPaste)) {
        ActionManager::Instance()->enableAction(ActionManager::TxtPaste, true);
        if (!TTSisWorking) {
            ActionManager::Instance()->enableAction(ActionManager::TxtDictation, true);
        }
    }
    m_txtRightMenu->popup(pos);
}

/**
 * @brief 图片菜单显示
 */
void WebRichTextEditor::showPictureMenu(const QPoint &pos)
{
    m_pictureRightMenu->popup(pos);
}

/**
 * @brief 语音菜单显示
 */
void WebRichTextEditor::showVoiceMenu(const QPoint &pos)
{
    m_voiceBlock.reset(new VNVoiceBlock);
    MetaDataParser dataParser;
    //解析json数据
    if (!dataParser.parse(m_menuJson, m_voiceBlock.get())) {
        return;
    }

    //语音文件不存在使用弹出提示
    if (!QFile(m_voiceBlock->voicePath).exists()) {
        //异步操作，防止阻塞前端事件
        QTimer::singleShot(0, this, [this] {
            VNoteMessageDialog audioOutLimit(VNoteMessageDialog::VoicePathNoAvail);
            audioOutLimit.exec();
            //删除语音文本
            deleteSelectText();
        });
        return;
    }

    //如果当前有语音处于转换状态就将语音转文字选项置灰
    ActionManager::Instance()->enableAction(ActionManager::VoiceToText, !OpsStateInterface::instance()->isVoice2Text());
    m_voiceRightMenu->popup(pos);
}

void WebRichTextEditor::onMenuActionClicked(QAction *action)
{
    ActionManager::ActionKind kind = ActionManager::Instance()->getActionKind(action);
    switch (kind) {
    case ActionManager::VoiceAsSave:
        //另存语音
        saveMP3As();
        break;
    case ActionManager::VoiceToText:
        //通知主窗口进行转写服务
        emit asrStart(m_voiceBlock.get());
        break;
    case ActionManager::VoiceDelete:
    case ActionManager::PictureDelete:
    case ActionManager::TxtDelete:
        deleteSelectText();
        break;
    case ActionManager::VoiceSelectAll:
    case ActionManager::PictureSelectAll:
    case ActionManager::TxtSelectAll: {
        //模拟全选快捷键ctrl+A
        QKeyEvent event(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
        QApplication::sendEvent(focusProxy(), &event);
        break;
    }
    case ActionManager::VoiceCopy:
    case ActionManager::PictureCopy:
    case ActionManager::TxtCopy:
        //直接调用web端的复制事件
        page()->triggerAction(QWebEnginePage::Copy);
        break;
    case ActionManager::VoiceCut:
    case ActionManager::PictureCut:
    case ActionManager::TxtCut:
        //直接调用web端的剪切事件
        page()->triggerAction(QWebEnginePage::Cut);
        break;
    case ActionManager::VoicePaste:
    case ActionManager::PicturePaste:
    case ActionManager::TxtPaste:
        //粘贴事件，从剪贴板获取数据
        onPaste(isVoicePaste());
        break;
    case ActionManager::PictureView:
        //查看图片
        viewPicture(m_menuJson.toString());
        break;
    case ActionManager::PictureSaveAs:
        //另存图片
        savePictureAs();
        break;
    case ActionManager::TxtSpeech: {
        // 如果正在朗读，先停止当前朗读，然后开始朗读新选中的文字
        if (VTextSpeechAndTrManager::instance()->isTextToSpeechInWorking()) {
            auto stopStatus = VTextSpeechAndTrManager::instance()->onStopTextToSpeech();
            if (VTextSpeechAndTrManager::Success != stopStatus) {
                qWarning() << "Stop text to speech failed with status:" << stopStatus;
            }
        }
        auto status = VTextSpeechAndTrManager::instance()->onTextToSpeech();
        if (VTextSpeechAndTrManager::Success != status) {
            qWarning() << "Text to speech failed with status:" << status;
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
            qWarning() << "Speech to text failed with status:" << status;
            QString errString = VTextSpeechAndTrManager::instance()->errorString(status);
            if (!errString.isEmpty()) {
                Q_EMIT popupToast(errString, status);
            }
        }
        break;
    }
    default:
        break;
    }
}

/**
 * @brief WebRichTextEditor::savePictureAs
 * 另存图片
 */
void WebRichTextEditor::savePictureAs()
{
    QString originalPath = m_menuJson.toString().replace("file://", ""); //获取原图片路径
    saveAsFile(originalPath, QStandardPaths::writableLocation(QStandardPaths::PicturesLocation), "image");
}

/**
 * @brief WebRichTextEditor::saveMP3As
 * 另存语音
 */
void WebRichTextEditor::saveMP3As()
{
    if (m_voiceBlock.isNull()) {
        return;
    }

    //获取历史使用的路径
    QString historyDir = setting::instance()->getOption(VNOTE_EXPORT_VOICE_PATH_KEY).toString();
    if (historyDir.isEmpty()) {
        historyDir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    }

    QString newPath = saveAsFile(m_voiceBlock->voicePath, historyDir, m_voiceBlock->voiceTitle);
    if (!newPath.isEmpty()) {
        setting::instance()->setOption(VNOTE_EXPORT_VOICE_PATH_KEY, QFileInfo(newPath).dir().path());
    }
}

/**
 * @brief WebRichTextEditor::saveAsFile
 * 另存文件
 * @param originalPath  原文件路径
 * @param dirPath 默认保存文件夹路径
 * @param defalutName 默认保存文件名
 * @return  保存的文件路径
 */
QString WebRichTextEditor::saveAsFile(const QString &originalPath, QString dirPath, const QString &defalutName)
{
    //存储文件夹默认为桌面
    if (dirPath.isEmpty()) {
        dirPath = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    }

    QFileInfo fileInfo(originalPath);
    QString filter = "*." + fileInfo.suffix();
    QString baseName = defalutName.isEmpty() ? fileInfo.baseName() : defalutName;
    QString dir = QString("%1/%2").arg(dirPath).arg(baseName + "." + fileInfo.suffix());
    //获取需要保存的文件位置，默认路径为用户图片文件夹，默认文件名为原文件名
    QString newPath = DFileDialog::getSaveFileName(this, "", dir, filter);
    if (newPath.isEmpty()) {
        return "";
    }
    //添加文件后缀
    if (!newPath.endsWith(fileInfo.suffix())) {
        newPath += ("." + fileInfo.suffix());
    }

    QFileInfo info(newPath);

    if (!QFileInfo(info.dir().path()).isWritable()) {
        //文件夹没有写权限
        VNoteMessageDialog audioOutLimit(VNoteMessageDialog::NoPermission);
        audioOutLimit.exec();
        return "";
    }
    if (info.exists()) {
        //文件已存在，删除原文件
        if (!info.isWritable()) {
            //文件没有写权限
            VNoteMessageDialog audioOutLimit(VNoteMessageDialog::NoPermission);
            audioOutLimit.exec();
            return "";
        }
        QFile::remove(newPath);
    }

    //复制文件
    if (!QFile::copy(originalPath, newPath)) {
        VNoteMessageDialog audioOutLimit(VNoteMessageDialog::SaveFailed);
        audioOutLimit.exec();
        qCritical() << "copy failed:" << originalPath << ";" << newPath;
        return "";
    }
    return newPath;
}

/**
 * @brief WebRichTextEditor::viewPicture
 * 查看图片
 * @param filePath 图片路径
 */
void WebRichTextEditor::viewPicture(const QString &filePath)
{
    if (imgView == nullptr) {
        imgView = new ImageViewerDialog(this);
    }
    //加载图片并显示 兼容编辑区图片src为file://绝对URL的情况
    QString path = filePath.startsWith("file://") ? filePath.mid(7) : filePath;
    imgView->open(path);
}


// Remove layout-breaking CSS properties from text, preserving content inside
// quoted string literals (e.g. CSS content:"..." values).
static QString removeLayoutCssProps(const QString &text)
{
    static const QRegularExpression layoutPropFilter(
        QStringLiteral("(?<![a-zA-Z-])(?:position|float|transform|-webkit-transform|-moz-transform|-ms-transform|-o-transform|inset|left|top|right|bottom|z-index)\\s*:[^;}\"']*;?"),
        QRegularExpression::CaseInsensitiveOption
    );
    QString result;
    result.reserve(text.size());
    int pos = 0;
    int len = text.size();
    while (pos < len) {
        int nextQuote = -1;
        QChar quoteChar;
        for (int j = pos; j < len; ++j) {
            QChar c = text[j];
            if (c == QLatin1Char('"') || c == QLatin1Char('\'')) {
                nextQuote = j;
                quoteChar = c;
                break;
            }
        }
        int segEnd = (nextQuote == -1) ? len : nextQuote;
        if (segEnd > pos) {
            QString segment = text.mid(pos, segEnd - pos);
            segment.remove(layoutPropFilter);
            result += segment;
        }
        if (nextQuote == -1)
            break;
        int closeQuote = text.indexOf(quoteChar, nextQuote + 1);
        if (closeQuote == -1) {
            result += text.mid(nextQuote);
            break;
        }
        result += text.mid(nextQuote, closeQuote - nextQuote + 1);
        pos = closeQuote + 1;
    }
    return result;
}

// Sanitize clipboard HTML: remove layout-breaking CSS properties only from
// real element style attributes and <style> block content, preserving all
// other text, attributes, and quoted CSS string literals.
static QString sanitizeClipboardHtml(const QString &input)
{
    QString result;
    result.reserve(input.size());
    int pos = 0;
    int len = input.size();

    while (pos < len) {
        int lt = input.indexOf(QLatin1Char('<'), pos);
        if (lt == -1) {
            result += input.mid(pos);
            break;
        }
        if (lt > pos)
            result += input.mid(pos, lt - pos);

        // Must be a tag: '<' followed by a letter or '/'
        if (lt + 1 >= len || (!input[lt + 1].isLetter() && input[lt + 1] != QLatin1Char('/'))) {
            result += QLatin1Char('<');
            pos = lt + 1;
            continue;
        }

        // Find tag end '>', respecting quoted attribute values
        int tagEnd = lt + 1;
        QChar quote = QChar::Null;
        while (tagEnd < len) {
            QChar c = input[tagEnd];
            if (quote != QChar::Null) {
                if (c == quote)
                    quote = QChar::Null;
            } else {
                if (c == QLatin1Char('"') || c == QLatin1Char('\''))
                    quote = c;
                else if (c == QLatin1Char('>'))
                    break;
            }
            tagEnd++;
        }
        if (tagEnd >= len) {
            result += input.mid(lt);
            break;
        }

        QString tag = input.mid(lt, tagEnd - lt + 1);

        // <style> block: sanitize CSS content (quote-aware)
        if (tag.startsWith(QLatin1String("<style"), Qt::CaseInsensitive) &&
            !tag.startsWith(QLatin1String("</style"), Qt::CaseInsensitive)) {
            int closeStart = input.indexOf(QLatin1String("</style>"), tagEnd + 1, Qt::CaseInsensitive);
            if (closeStart == -1) {
                result += input.mid(lt);
                break;
            }
            QString cssContent = input.mid(tagEnd + 1, closeStart - tagEnd - 1);
            result += tag + removeLayoutCssProps(cssContent) + QLatin1String("</style>");
            pos = closeStart + 8;
            continue;
        }

        // Regular tag: scan attributes, clean only real style= values
        QString cleanedTag;
        cleanedTag.reserve(tag.size());
        int i = 1;  // skip '<'
        cleanedTag += QLatin1Char('<');
        // Copy tag name
        while (i < tag.size() && !tag[i].isSpace() && tag[i] != QLatin1Char('>') && tag[i] != QLatin1Char('/'))
            cleanedTag += tag[i++];

        while (i < tag.size()) {
            while (i < tag.size() && tag[i].isSpace())
                cleanedTag += tag[i++];
            if (i >= tag.size() || tag[i] == QLatin1Char('>') || tag[i] == QLatin1Char('/')) {
                cleanedTag += tag.mid(i);
                break;
            }
            // Read attribute name
            int nameStart = i;
            while (i < tag.size() && tag[i] != QLatin1Char('=') && !tag[i].isSpace() &&
                   tag[i] != QLatin1Char('>') && tag[i] != QLatin1Char('/'))
                i++;
            QString attrName = tag.mid(nameStart, i - nameStart);
            cleanedTag += attrName;
            // Skip whitespace, check for '='
            while (i < tag.size() && tag[i].isSpace())
                cleanedTag += tag[i++];
            if (i < tag.size() && tag[i] == QLatin1Char('=')) {
                cleanedTag += QLatin1Char('=');
                i++;
                while (i < tag.size() && tag[i].isSpace()) { cleanedTag += tag[i]; i++; }
                if (i < tag.size() && (tag[i] == QLatin1Char('"') || tag[i] == QLatin1Char('\''))) {
                    QChar q = tag[i];
                    int valStart = i + 1;
                    int valEnd = valStart;
                    while (valEnd < tag.size() && tag[valEnd] != q) valEnd++;
                    QString value = tag.mid(valStart, valEnd - valStart);
                    if (attrName.compare(QLatin1String("style"), Qt::CaseInsensitive) == 0)
                        value = removeLayoutCssProps(value);
                    cleanedTag += q + value + q;
                    i = valEnd + 1;
                } else {
                    int valStart = i;
                    while (i < tag.size() && !tag[i].isSpace() && tag[i] != QLatin1Char('>'))
                        i++;
                    QString value = tag.mid(valStart, i - valStart);
                    if (attrName.compare(QLatin1String("style"), Qt::CaseInsensitive) == 0)
                        value = removeLayoutCssProps(value);
                    cleanedTag += value;
                }
            }
        }
        result += cleanedTag;
        pos = tagEnd + 1;
    }
    return result;
}

void WebRichTextEditor::onPaste(bool isVoicePaste)
{
    //获取剪贴板信息
    QClipboard *clipboard = QApplication::clipboard();
    const QMimeData *mimeData = clipboard->mimeData();

    //语音插件复制不经过系统剪切板,粘贴无法通过剪切板内容判断，直接调用前端粘贴事件
    if (isVoicePaste) {
        //防御性检查：语音数据通常不经过系统剪贴板，但此处兜底拦截剪贴板中可能存在的大文本
        if (mimeData->text().length() > MAX_NOTE_CONTENT_LEN) {
            VNoteMessageDialog contentTooLong(VNoteMessageDialog::ContentTooLong);
            contentTooLong.exec();
            return;
        }
        return page()->triggerAction(QWebEnginePage::Paste);
    }

    //识别语音类数据
    auto html = mimeData->html();
    if (html.contains(QRegularExpression("<div class=\"[^\"]*voiceBox"))) {
        //统一使用纯文本长度计量，保证所有粘贴路径的阈值校验一致
        if (mimeData->text().length() > MAX_NOTE_CONTENT_LEN) {
            VNoteMessageDialog contentTooLong(VNoteMessageDialog::ContentTooLong);
            contentTooLong.exec();
            return;
        }
        JsContent::instance()->callJsPasteHtml(html);
        return;
    }

    //存在文件url
    if (mimeData->hasUrls()) {
        QStringList paths;
        for (auto url : mimeData->urls()) {
            paths.push_back(url.path());
        }
        JsContent::instance()->insertImages(paths);
    } else if (mimeData->hasImage()) {
        JsContent::instance()->insertImages(qvariant_cast<QImage>(mimeData->imageData()));
    } else {
        if (mimeData->text().length() > MAX_NOTE_CONTENT_LEN) {
            VNoteMessageDialog contentTooLong(VNoteMessageDialog::ContentTooLong);
            contentTooLong.exec();
            return;
        }
        //拦截剪贴板HTML，仅清洗真实 style 属性值和 <style> 块中破坏文档流的CSS属性
        if (!html.isEmpty()) {
            html = sanitizeClipboardHtml(html);
            if (!html.isEmpty()) {
                JsContent::instance()->callJsPasteHtml(html);
                return;
            }
        }
        //HTML为空时回退原生粘贴，保留纯文本粘贴行为
        page()->triggerAction(QWebEnginePage::Paste);
    }
}

void WebRichTextEditor::contextMenuEvent(QContextMenuEvent *e)
{
    QPoint globalPos = e->globalPos();
    QPoint pos = e->pos();
    //菜单y坐标为负数时，右键菜单显示在编辑区中间
    if (pos.y() < 0 || pos.y() > height()) {
        pos = rect().center();
        globalPos = mapToGlobal(pos);
    }
    switch (m_menuType) {
    case PictureMenu:
        //图片菜单
        showPictureMenu(globalPos);
        break;
    case VoiceMenu:
        //语音菜单
        showVoiceMenu(globalPos);
        break;
    case TxtMenu:
        //文字菜单
        showTxtMenu(globalPos);
        //显示编辑工具栏
        onShowEditToolbar(mapFromGlobal(m_txtRightMenu->pos()));
        break;
    default:
        break;
    }
}

/**
 * @brief WebRichTextEditor::dragEnterEvent
 * 拖拽移入， 覆盖父类方法
 * @param event
 */
void WebRichTextEditor::dragEnterEvent(QDragEnterEvent *event)
{
    // 只接受图片文件的拖拽（jpg, png, bmp）
    if (event->mimeData()->hasUrls()) {
        bool hasValidImage = false;
        for (const auto &url : event->mimeData()->urls()) {
            QString suffix = QFileInfo(url.path()).suffix().toLower();
            if (suffix == "jpg" || suffix == "png" || suffix == "bmp") {
                hasValidImage = true;
                break;
            }
        }
        if (hasValidImage) {
            event->acceptProposedAction();
        } else {
            event->ignore();
        }
    } else if (event->mimeData()->hasImage()) {
        event->acceptProposedAction();
    } else {
        event->ignore();
    }
}

/**
 * @brief WebRichTextEditor::dragLeaveEvent
 * 拖拽移出， 覆盖父类方法
 * @param event
 */
void WebRichTextEditor::dragLeaveEvent(QDragLeaveEvent *event)
{
    Q_UNUSED(event);
}

/**
 * @brief WebRichTextEditor::dragMoveEvent
 * 拖拽移动， 覆盖父类方法
 * @param e
 */
void WebRichTextEditor::dragMoveEvent(QDragMoveEvent *e)
{
    // 只接受图片文件的拖拽（jpg, png, bmp）
    if (e->mimeData()->hasUrls()) {
        bool hasValidImage = false;
        for (const auto &url : e->mimeData()->urls()) {
            QString suffix = QFileInfo(url.path()).suffix().toLower();
            if (suffix == "jpg" || suffix == "png" || suffix == "bmp") {
                hasValidImage = true;
                break;
            }
        }
        if (hasValidImage) {
            e->acceptProposedAction();
        } else {
            e->ignore();
        }
    } else if (e->mimeData()->hasImage()) {
        e->acceptProposedAction();
    } else {
        e->ignore();
    }
}

void WebRichTextEditor::dropEvent(QDropEvent *event)
{
    // 获取文件路径
    if (event->mimeData()->hasUrls()) {
        QStringList paths;
        //获取文件路径
        for (auto url : event->mimeData()->urls()) {
            paths.push_back(url.path());
        }
        JsContent::instance()->insertImages(paths); //向web端发送路径
    }
}

void WebRichTextEditor::deleteSelectText()
{
    //向焦点代理窗口发送delete按键，删除选中内容
    QKeyEvent event(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(focusProxy(), &event);
}

void WebRichTextEditor::onThemeChanged()
{
    DGuiApplicationHelper *dAppHelper = DGuiApplicationHelper::instance();
    DPalette dp = dAppHelper->applicationPalette();
    //获取系统高亮色
    QString activeHightColor = dp.color(DPalette::Active, DPalette::Highlight).name();
    QString disableHightColor = dp.color(DPalette::Disabled, DPalette::Highlight).name();
    page()->setBackgroundColor(dp.base().color());
    //获取系统主题类型
    DGuiApplicationHelper::ColorType theme = dAppHelper->themeType();
    emit JsContent::instance()->callJsSetTheme(theme, activeHightColor, disableHightColor, dp.base().color().name());
}

void WebRichTextEditor::onShowEditToolbar(const QPoint &pos)
{
    QPoint menuPoint = pos;
    menuPoint.setX(menuPoint.x() - 9);
    int width = this->width() - menuPoint.x() - 395;
    if (width < 0) {
        menuPoint.setX(menuPoint.x() + width);
    }
    if (menuPoint.y() < 100) { //工具栏显示在右键菜单下方
        menuPoint.setY(menuPoint.y() + 15 + m_txtRightMenu->height());
    } else {
        //窗无口正常显示右键菜单时，菜单左上角坐标=鼠标位置，工具栏显示在右键菜单上方
        menuPoint.setY(menuPoint.y() - 45);
        //下边界保护：与 X 方向的右边界回退对称，为工具栏及向下展开的字体下拉栏预留空间，
        //避免非最大化窗口在页面底部右键时工具栏偏下、字体下拉栏超出编辑区可视下边界而显示不全。
        //仅在编辑区有有效可视高度时生效，避免尺寸未知(0)时误判。
        if (this->height() > 0) {
            int maxMenuY = this->height() - kAirPopoverHeight - kFontDropdownMaxHeight;
            if (maxMenuY < 0) {
                //编辑区过矮，无法同时容纳工具栏与下拉栏，退化为只保证工具栏自身不溢出可视下边界
                maxMenuY = this->height() - kAirPopoverHeight;
            }
            if (maxMenuY < 0) {
                maxMenuY = 0;
            }
            if (menuPoint.y() > maxMenuY) {
                menuPoint.setY(maxMenuY);
            }
        }
    }
    //记录编辑工具栏的坐标位置
    m_editToolbarRect = QRect(menuPoint, QPoint(menuPoint.x() + 290 + 85, menuPoint.y() + 35));
    emit JsContent::instance()->calllJsShowEditToolbar(menuPoint.x(), menuPoint.y());
}

void WebRichTextEditor::onHideEditToolbar()
{
    //当前鼠标位置不在编辑工具栏上，则隐藏编辑工具栏
    if (!m_editToolbarRect.contains(mapFromGlobal(QCursor::pos()))) {
        emit JsContent::instance()->callJsHideEditToolbar();
    }
}

/**
 * @brief onLoadFinsh
 * 与web端通信建立完成
 */
void WebRichTextEditor::onLoadFinsh()
{
    //再次设置笔记内容
    if (m_noteData && !m_loadFinshSign) {
        if (m_noteData->htmlCode.isEmpty()) {
            emit JsContent::instance()->callJsInitData(m_noteData->metaDataRef().toString());
        } else {
            emit JsContent::instance()->callJsSetHtml(m_noteData->htmlCode);
        }
    }
    m_loadFinshSign = true;
}

void WebRichTextEditor::setData(VNoteItem *data, const QString &reg)
{
    //切换笔记时隐藏编辑工具栏，避免下拉状态残留
    emit JsContent::instance()->callJsHideEditToolbar();

    if (nullptr == data) {
        this->setVisible(false);
        //无数据时先保存之前数据
        updateNote();
        //解绑当前数据
        unboundCurrentNoteData();
        return;
    }
    this->setVisible(true);
    //清除选中需重新加载，解决匹配字符显示灰色问题
    bool reSet = !m_searchKey.isEmpty() && reg.isEmpty();
    m_searchKey = reg;
    if (m_noteData != data || reSet) { //笔记切换或清除搜索结果时设置笔记内容
        m_updateTimer->stop();
        updateNote();
        m_noteData = data;
        if (m_loadFinshSign) {
            if (data->htmlCode.isEmpty()) {
                emit JsContent::instance()->callJsInitData(data->metaDataRef().toString());
            } else {
                emit JsContent::instance()->callJsSetHtml(data->htmlCode);
            }
        }
        m_updateTimer->start();
    } else { //笔记相同时执行搜索
        findText(reg);
    }
}

bool WebRichTextEditor::isVoicePaste()
{
    //调用web前端接口
    return JsContent::instance()->callJsSynchronous(page(), "returnCopyFlag()").toBool();
}

void WebRichTextEditor::shortcutPopupMenu()
{
    //同步获取菜单类型与参数
    QMap<QString, QVariant> param = JsContent::instance()->callJsSynchronous(page(), "isRangeVoice()").toMap();
    if (2 == param.size()) {
        m_menuType = static_cast<Menu>(param["flag"].toInt());
        m_menuJson = param["info"];
        //根据光标位置显示菜单
        if (m_mouseClickPos.x() < 0 || TxtMenu == m_menuType) {
            //模拟发送菜单键事件
            QKeyEvent event(QEvent::KeyPress, Qt::Key_Menu, Qt::NoModifier);
            QApplication::sendEvent(focusProxy(), &event);
            return;
        }
        //语音与图片菜单，根据鼠标选中图片或语音时的位置显示菜单
        if (VoiceMenu == m_menuType) {
            showVoiceMenu(m_mouseClickPos);
        } else if (PictureMenu == m_menuType) {
            showPictureMenu(m_mouseClickPos);
        }
    }
}

void WebRichTextEditor::clearJSContent()
{
    if (this->isVisible()) {
        connect(JsContent::instance(), &JsContent::setDataFinsh, this, &WebRichTextEditor::onSetDataFinsh);
        emit JsContent::instance()->callJsSetHtml("");

        // 开启100ms事件循环，保证js页面内容被刷新
        QEventLoop eveLoop;
        QTimer::singleShot(100, &eveLoop, SLOT(quit()));
        eveLoop.exec();
        disconnect(JsContent::instance(), &JsContent::setDataFinsh, this, &WebRichTextEditor::onSetDataFinsh);
    }
}

bool WebRichTextEditor::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::MouseButtonPress && o == focusProxy()) {
        QMouseEvent *pressEvent = dynamic_cast<QMouseEvent *>(e);
        if (pressEvent && pressEvent->button() == Qt::LeftButton) {
            m_isMouseSelecting = true;
        }
    }

    if (e->type() == QEvent::MouseButtonRelease) {
        QMouseEvent *releaseEvent = dynamic_cast<QMouseEvent *>(e);
        if (releaseEvent && releaseEvent->button() == Qt::LeftButton) {
            if (o == focusProxy()) {
                m_mouseClickPos = releaseEvent->globalPos();
            } else if (m_isMouseSelecting && m_loadFinshSign) {
                page()->runJavaScript(
                    "if (window.getSelection().toString()) {"
                    "  setTimeout(function() {"
                    "    $('#summernote').summernote('airPopover.update');"
                    "  }, 10);"
                    "}"
                );
            }
            m_isMouseSelecting = false;
        }
    }
    return QWebEngineView::eventFilter(o, e);
}
