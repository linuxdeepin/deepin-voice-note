// SPDX-FileCopyrightText: 2023-2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ut_exportnoteworker.h"
#include "task/exportnoteworker.h"
#include "common/vnotedatamanager.h"
#include "common/vnoteitem.h"

#include <QApplication>
#include <QDir>
#include <QList>
#include <QTemporaryDir>
#include <QFile>

void UT_ExportNoteWorker::SetUp()
{
    QDir().mkpath(QStringLiteral("test"));
    VNOTE_ALL_NOTES_MAP *notes = VNoteDataManager::instance()->getAllNotesInFolder();
    if (notes && !notes->notes.isEmpty()) {
        VNOTE_ITEMS_MAP *tmp = notes->notes.first();
        if (tmp && !tmp->folderNotes.isEmpty()) {
            m_noteList.push_back(tmp->folderNotes.first());
            for (auto it : tmp->folderNotes.first()->datas.dataConstRef()) {
                if (it->getType() == VNoteBlock::Voice) {
                    m_block = it;
                    break;
                }
            }
        }
    }
    note = new VNoteItem();
    note->htmlCode = "<div> <p> <p> </div>";
    m_noteList.push_back(note);
}

void UT_ExportNoteWorker::TearDown()
{
    delete note;
    QDir("test").removeRecursively();
}

UT_ExportNoteWorker::UT_ExportNoteWorker()
{
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_exportText_001)
{
    ExportNoteWorker work(QCoreApplication::applicationDirPath(), ExportNoteWorker::ExportText, m_noteList);
    work.run();
    EXPECT_EQ(work.m_exportType, ExportNoteWorker::ExportText);
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_exportAllVoice_001)
{
    ExportNoteWorker work(QCoreApplication::applicationDirPath(), ExportNoteWorker::ExportVoice, m_noteList);
    work.run();
    EXPECT_EQ(work.m_exportType, ExportNoteWorker::ExportVoice);
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_exportOneVoice_002)
{
    QString metadata = "{\"createTime\":\"2021-09-16 17:19:22.065\",\"state\":false,\"text\":\"\",\"title\":\"20210916 17.19.22\",\"transSize\":\"00:01\",\"type\":2,"
                       "\"voicePath\":\"/home/uos/.local/share/deepin/deepin-voice-note/voicenote/0020210916171920.mp3\",\"voiceSize\":1420}";
    ExportNoteWorker work(QCoreApplication::applicationDirPath(), ExportNoteWorker::ExportVoice, m_noteList);
    EXPECT_EQ(ExportNoteWorker::Savefailed, work.exportOneVoice(metadata)) << "has data";

    metadata = "{}";
    EXPECT_EQ(ExportNoteWorker::NoteInvalid, work.exportOneVoice(metadata)) << "not have data";
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_checkPath_001)
{
    ExportNoteWorker work(QCoreApplication::applicationDirPath(), ExportNoteWorker::ExportVoice, m_noteList);
    EXPECT_EQ(work.checkPath(), ExportNoteWorker::ExportOK);
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_exportAsHtml_001)
{
    ExportNoteWorker work("test", ExportNoteWorker::ExportHtml, m_noteList);
    work.run();
    EXPECT_EQ(ExportNoteWorker::ExportOK, work.exportAsHtml());
    EXPECT_EQ(work.m_exportType, ExportNoteWorker::ExportHtml);
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_exportAsHtml_002)
{
    ExportNoteWorker work("/test", ExportNoteWorker::ExportHtml, m_noteList);
    work.run();
    EXPECT_EQ(ExportNoteWorker::Savefailed, work.exportAsHtml());
    EXPECT_EQ(work.m_exportType, ExportNoteWorker::ExportHtml);
}

TEST_F(UT_ExportNoteWorker, UT_ExportNoteWorker_getExportFileName_001)
{
    ExportNoteWorker work("/test", ExportNoteWorker::ExportHtml, m_noteList);
    EXPECT_EQ("123.txt", work.getExportFileName("123", ".txt"));
}


TEST_F(UT_ExportNoteWorker, BUG378849_exportTextOmitsVoiceToTextPlaceholder)
{
    QTemporaryDir dir;
    ASSERT_TRUE(dir.isValid());

    VNoteItem legacyNote;
    legacyNote.noteTitle = QStringLiteral("legacy-voice-note");
    legacyNote.htmlCode = QStringLiteral(
        "<div class=\"voiceBox\">"
        "<div class=\"title\">20261008 16.49.10</div>"
        "<div class=\"voiceToTextLabel\">"
        "<div class=\"voiceToTextIcon\"></div>"
        "<div class=\"translatingLabel\">正在转为文字</div>"
        "</div>"
        "<div class=\"translateText\">1234567</div>"
        "</div>");

    ExportNoteWorker worker(dir.path(), ExportNoteWorker::ExportText, {&legacyNote});
    ASSERT_EQ(ExportNoteWorker::ExportOK, worker.exportText());

    QFile exported(dir.filePath(QStringLiteral("legacy-voice-note.txt")));
    ASSERT_TRUE(exported.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString text = QString::fromUtf8(exported.readAll());
    EXPECT_FALSE(text.contains(QStringLiteral("正在转为文字")));
    EXPECT_TRUE(text.contains(QStringLiteral("1234567")));
}
