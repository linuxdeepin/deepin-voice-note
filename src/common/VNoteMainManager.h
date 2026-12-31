// Copyright (C) 2019 ~ 2026 Uniontech Software Technology Co.,Ltd.
// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef VNOTEMAINMANAGER_H
#define VNOTEMAINMANAGER_H

#include "vnotedatamanager.h"
#include "vnoteforlder.h"
#include "vnoteitem.h"

#include <QEventLoop>
#include <QVariantMap>

class WebRichTextManager;
class VoiceNoteDBusService;

class VNoteMainManager : public QObject
{
    Q_OBJECT
public:
    enum SaveAsType {
        Note = 0, //保存笔记
        Text, //txt类型
        Html, //html类型
        Voice, //语音类型
    };
    Q_ENUM(SaveAsType)

    static QString noteSaveNameFilters();
    static SaveAsType saveAsTypeFromNameFilter(const QString &filter);

    static VNoteMainManager* instance();
    static bool hasExistingFolders();
    Q_INVOKABLE void prepareWorkspace();
    Q_INVOKABLE void start();
    void initNote();
    void initQMLRegister();

    // D-Bus 和内部使用的公共接口
    VNoteFolder* getFloderByIndex(const int &index);
    VNoteFolder* getFloderById(const int &id);
    int getFloderIndexById(const int &id);
    VNoteItem* getNoteById(const int &id);

    Q_INVOKABLE void vNoteFloderChanged(const int &index);
    Q_INVOKABLE void vNoteFloderChangedById(const int &folderId);
    Q_INVOKABLE void vNoteChanged(const int &index);
    void vNoteChangedWithUIUpdate(const int &noteId);
    Q_INVOKABLE void vNoteCreateFolder();
    Q_INVOKABLE bool vNoteDeleteFolder(const int &index);
    Q_INVOKABLE bool vNoteDeleteFolderById(const int &folderId);
    Q_INVOKABLE void createNote();
    Q_INVOKABLE void createNoteInFolderId(const int &folderId);
    Q_INVOKABLE bool deleteNote(const QList<int> &index);
    Q_INVOKABLE void moveNotes(const QVariantList &index, const int &folderIndex);
    Q_INVOKABLE void moveNotesToFolderId(const QVariantList &noteIds, const int &folderId);
    Q_INVOKABLE void saveAs(const QVariantList &index, const QString &path, const SaveAsType type = Note);
    Q_INVOKABLE void saveNotesWithFormatDialog(const QVariantList &noteIds);
    Q_INVOKABLE void updateTop(const int &id, const bool &top);
    Q_INVOKABLE bool getTop();
    Q_INVOKABLE void updateSort(const int &src, const int &dst);
    Q_INVOKABLE void updateSortByFolderIds(const QVariantList &folderIds);
    Q_INVOKABLE void renameFolder(const int &index, const QString &name);
    Q_INVOKABLE void renameFolderById(const int &folderId, const QString &name);
    Q_INVOKABLE void renameNote(const int &index, const QString &newName);
    Q_INVOKABLE QString getNotePlainTitle(const int &noteId);
    Q_INVOKABLE QString makeHighlightedTitle(const QString &title) const;
    Q_INVOKABLE void vNoteSearch(const QString &text);
    Q_INVOKABLE void updateNoteWithResult(const QString &result);
    Q_INVOKABLE void updateNoteWithResultForNote(int noteId, const QString &result);
    Q_INVOKABLE int loadSearchNotes(const QString &key);
    Q_INVOKABLE int loadAudioSource();
    Q_INVOKABLE void changeAudioSource(const int &source);
    Q_INVOKABLE bool canInsertImages(const QList<QUrl> &filePaths) const;
    Q_INVOKABLE void insertImages(const QList<QUrl> &filePaths);
    Q_INVOKABLE void checkNoteVoice(const QVariantList &index);
    Q_INVOKABLE void checkNoteText(const QVariantList &index);
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE bool isInSearchMode() const;
    Q_INVOKABLE void preViewShortcut(const QPointF &point);
    Q_INVOKABLE void showPrivacy();
    Q_INVOKABLE void resumeVoicePlayer();
    Q_INVOKABLE void forceExit(bool needWait = false);
    Q_INVOKABLE bool isVoiceToText();
    Q_INVOKABLE QString getSavedTextPath();
    Q_INVOKABLE QString getSavedVoicePath();
    Q_INVOKABLE void saveUserSelectedPath(const QString &path, const SaveAsType type);
    Q_INVOKABLE void reloadAfterMigration();
    Q_INVOKABLE bool openUosAiInAppStore();
    Q_INVOKABLE bool isWeakGpuPlatform() const;

    /**
     * @brief 获取当前笔记 ID
     */
    Q_INVOKABLE int currentNoteId() const;

    /**
     * @brief 检查指定笔记是否有文本内容
     * @param noteId 笔记 ID
     * @return true 有文本内容，false 无文本内容
     */
    Q_INVOKABLE bool hasNoteText(int noteId);

    /**
     * @brief 在指定笔记的 HTML 中插入语音转文字结果
     * @param noteId 笔记 ID
     * @param voiceId 语音块唯一标识（UUID，用于精确定位语音元素）
     * @param text 转换结果文本
     */
    void insertVoiceTextToNote(int noteId, const QString &voiceId, const QString &text);
    void insertVoiceTextToTiptapNote(int noteId, const QString &voiceId, const QString &text);
    bool updateVoiceBlockText(QJsonObject &node, const QString &voiceId, const QString &text);

signals:
    void initialDataReady();
    void finishedFolderLoad(const QList<QVariantMap> &foldersData);
    void updateNotes(const QList<QVariantMap> &notesData, const int &selectIndex);
    void selectNoteByIndex(const int &selectIndex);
    void addNoteAtHead(const QVariantMap &noteData);
    void addFolderFinished(const QVariantMap &folderData);
    void notesDeleted(const QVariantMap &folderIdToDeletedCount);
    void noSearchResult();
    void searchFinished(const QList<QVariantMap> &notesData, const QString &key);
    void moveFinished(const QVariantList &index, const int &srcFolderIndex, const int &dstFolderIndex);
    void moveFinishedByFolderId(const QVariantList &noteIds, const int &srcFolderId, const int &dstFolderId, const QVariantMap &folderIdToCount);
    void needUpdateNote(int noteId);
    void updateRichTextSearch(const QString &key);
    void scrollChange(const bool &isTop);
    void updateEditNote(const int &noteId, const QString &time);
    void noteTitleChanged(const int &noteId, const QString &newTitle);
    void currentNoteChanged(const int &noteId, const QString &title);
    void saveVoiceStateChanged(bool enabled);
    void voiceToTextStateChanged(bool isConverting);
    /**
     * @brief 笔记数据已更新信号（用于刷新编辑器）
     */
    void noteDataUpdated(int noteId);

private slots:
    void onVNoteFoldersLoaded();
    void onExportFinished(int err);
    void onNoteChanged();
    void updateSearch();
    void onRichTextSaveFinished();

private:
    enum class PendingAction {
        None,
        SwitchNote,
        SwitchFolder,
        CreateNote,
        Quit
    };

    VNoteMainManager();
    void initData();
    void initConnections();
    int loadNotepads();
    int loadNotes(VNoteFolder *folder);
    void insertVoice(const QString &path, qint64 size);
    void loadSettings();
    bool hasActiveVoiceToTextTaskForNote(int noteId) const;
    bool hasActiveVoiceToTextTaskInFolder(qint64 folderId) const;
    bool saveCurrentNoteBeforeAction(PendingAction action, int targetId = -1);
    void doSwitchNote(int noteId);
    void doSwitchFolderById(int folderId);
    void doCreateNote(int folderId);
    void finishExit(bool needWait);

    VNoteItem* deleteNoteById(const int &id);

private:
    int m_currentFolderIndex {-1};
    int m_currentNoteId {-1};
    int m_currentHasTop {0};
    QList<VNoteItem*> m_noteItems;
    QStringList m_folderSort;
    WebRichTextManager *m_richTextManager {nullptr};
    VoiceNoteDBusService *m_dbusService {nullptr};
    bool m_initialized {false};
    bool m_webEngineInitialized {false};
    QString m_searchText;
    QEventLoop m_eventloop;
    PendingAction m_pendingAction {PendingAction::None};
    int m_pendingNoteId {-1};
    int m_pendingFolderId {-1};
    int m_pendingFolderAfterSaveId {-1};
    QList<int> m_pendingCreateFolderIds;
    bool m_exitRequested {false};
    bool m_exitNeedWait {false};
};

#endif // VNOTEMAINMANAGER_H
