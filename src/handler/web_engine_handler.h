// SPDX-FileCopyrightText: 2024-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef WEBENGINEHANDLER_H
#define WEBENGINEHANDLER_H

#include "actionmanager.h"

#include <QVariant>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QEventLoop>
#include <QUrl>

#include <QVariantMap>
#include <QTimer>

#include "webkit/wpebridge.h"

#include "vnote_message_dialog_handler.h"

class QDBusInterface;

class VNVoiceBlock;
class VoicePlayerHandler;
class VoiceToTextHandler;

class WebEngineHandler : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QObject *target READ target WRITE setTarget NOTIFY targetChanged FINAL)
    // 拖拽光标拦截目标：与 target 不同，tiptap 模式下可见编辑视图是独立的
    // 网页视图（target 指向隐藏的 summernote 视图），需要把 DragEnter/
    // DragMove/Drop 拦截逻辑单独挂到可见视图上，否则引擎对 DragEnter
    // 无条件 accept，导致不支持格式显示绿色"+"。
    Q_PROPERTY(QObject *dragFilterTarget READ dragFilterTarget WRITE setDragFilterTarget NOTIFY dragFilterTargetChanged FINAL)

public:
    enum Menu {
        PictureMenu = 0,
        VoiceMenu,
        TxtMenu,
        MaxMenu,
    };
    Q_ENUM(Menu)

    explicit WebEngineHandler(QObject *parent = nullptr);

    QObject *target() const;
    void setTarget(QObject *targetWebEngine);
    Q_SIGNAL void targetChanged();

    QObject *dragFilterTarget() const;
    void setDragFilterTarget(QObject *targetWebEngine);
    Q_SIGNAL void dragFilterTargetChanged();

    QVariant callJsSynchronous(const QString &function);

Q_SIGNALS:
    // 请求右键菜单
    void requestShowMenu(Menu type, const QPoint &pos);
    // 请求同步调用Js函数
    void requesetCallJsSynchronous(const QString &func);
    // 触发 web 常用文本操作（WpeWebAction 数值，QML 侧统一按 int 处理）
    void triggerWebAction(int action);

    // 请求弹出提示对话框
    void requestMessageDialog(VNoteMessageDialogHandler::MessageType type);

    void loadRichText();

    void viewPicture(const QString &filePath);

    void popupToast(const QString &message, int msgId);

    void playingVoice(bool isPlay);

    void saveAudio();
    void createNote();

public Q_SLOTS:
    // for qml
    void onCallJsResult(const QVariant &result);
    // 上下文菜单请求（WpeWebEngineView 合成的属性表）
    void onContextMenuRequested(const QVariantMap &request);
    void onInsertVoiceItem(const QString &voicePath, quint64 voiceSize);

    // for c++
    void onThemeChanged();
    void onSaveMenuParam(int type, const QVariant &json);
    void onMenuClicked(ActionManager::ActionKind kind);
    void onPaste(bool isVoice);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initFontsInformation();
    void connectWebContent();

    void processVoiceMenuRequest(const QVariantMap &request);
    void processTextMenuRequest(const QVariantMap &request);
    void processPictureMenuRequest(const QVariantMap &request);

    bool isVoicePaste();

    bool saveMP3();
    void savePictureAs();
    QString saveAsFile(const QString &originalPath, QString dirPath, const QString &defalutName);

private:
    QObject *m_targetWebEngine { nullptr };  // 关联的 qml WebEngineView
    QPointer<QObject> m_dragFilterTarget;    // 拖拽事件拦截目标（可见编辑视图）

    VoicePlayerHandler *m_voicePlayerHandler { nullptr };  // 语音播放管理
    VoiceToTextHandler *m_voiceToTextHandler { nullptr };  // 语音转文字管理

    QRect m_editToolbarRect;

    Menu menuType { MaxMenu };  // 菜单类型
    QVariant menuJson;          // 菜单数据

    QSharedPointer<VNVoiceBlock> m_voiceBlock { nullptr };  // 待另存的语音数据

    // 音频服务dbus接口 (org.deepin.dde.Audio)
    QDBusInterface *m_appearanceDBusInterface { nullptr };

    QStringList m_fontList;  // 字体列表
    QString m_defaultFont;   // 默认字体

    QList<QUrl> m_dragImageCheckUrls;
    bool m_dragCanInsertImages { false };

    QVariant m_callJsResult;  // js 函数调用返回值
    QEventLoop m_callJsLoop;  // js 函数调用等待
};

#endif  // WEBENGINEHANDLER_H
