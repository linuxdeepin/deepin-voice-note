// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Unit tests for commit 078559b7ea89 playback guard logic in WebEngineHandler.
//
// Two behavioral changes under test:
//   1. recoderStateChange lambda: play button enabled ONLY in Idle state.
//      Previously (type != Recording) meant Paused was enabled; now
//      (type == Idle) means Paused is disabled.
//   2. voicePlaybackRequested lambda: new guard rejects playback when
//      recorder is Recording or Paused; allows only when Idle.
//
// Branch list for recoderStateChange lambda:
// B1: type == Idle      -> enablePlayButton = true  | case: RecoderStateChange_Idle_EnablesPlayback
// B2: type == Recording -> enablePlayButton = false | case: RecoderStateChange_Recording_DisablesPlayback
// B3: type == Paused    -> enablePlayButton = false | case: RecoderStateChange_Paused_DisablesPlayback
//
// Branch list for voicePlaybackRequested lambda:
// B1: recorderType == Recording -> early return (no playVoice) | case: VoicePlaybackRequested_Recording_BlocksPlayback
// B2: recorderType == Paused    -> early return (no playVoice) | case: VoicePlaybackRequested_Paused_BlocksPlayback
// B3: recorderType == Idle      -> playVoice called             | case: VoicePlaybackRequested_Idle_AllowsPlayback

#include "web_engine_handler.h"
#include "voice_player_handler.h"
#include "voice_recoder_handler.h"
#include "voice_to_text_handler.h"
#include "tiptapchannelbridge.h"
#include "jscontent.h"

#include <gtest/gtest.h>
#include <QSignalSpy>
#include <QEventLoop>
#include <QTimer>

// Pump event loop to drain queued callbacks from playVoice's onStop path.
static void pumpEvents(int ms = 50)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// ===========================================================================
// recoderStateChange lambda: play button enable logic
// ===========================================================================

TEST(WebEnginePlaybackGuardUT, RecoderStateChange_Idle_EnablesPlayback)
{
    // Arrange
    WebEngineHandler h;
    QSignalSpy spy(JsContent::instance(), &JsContent::callJsSetVoicePlayBtnEnable);
    ASSERT_TRUE(spy.isValid());

    // Act
    emit VoiceRecoderHandler::instance()->recoderStateChange(VoiceRecoderHandler::Idle);

    // Assert
    ASSERT_EQ(spy.count(), 1);
    EXPECT_TRUE(spy.takeFirst().at(0).toBool());
    EXPECT_TRUE(TiptapChannelBridge::instance()->m_voicePlaybackAllowed);
}

TEST(WebEnginePlaybackGuardUT, RecoderStateChange_Recording_DisablesPlayback)
{
    // Arrange
    WebEngineHandler h;
    QSignalSpy spy(JsContent::instance(), &JsContent::callJsSetVoicePlayBtnEnable);
    ASSERT_TRUE(spy.isValid());

    // Act
    emit VoiceRecoderHandler::instance()->recoderStateChange(VoiceRecoderHandler::Recording);

    // Assert
    ASSERT_EQ(spy.count(), 1);
    EXPECT_FALSE(spy.takeFirst().at(0).toBool());
    EXPECT_FALSE(TiptapChannelBridge::instance()->m_voicePlaybackAllowed);
}

TEST(WebEnginePlaybackGuardUT, RecoderStateChange_Paused_DisablesPlayback)
{
    // Arrange
    WebEngineHandler h;
    QSignalSpy spy(JsContent::instance(), &JsContent::callJsSetVoicePlayBtnEnable);
    ASSERT_TRUE(spy.isValid());

    // Act
    emit VoiceRecoderHandler::instance()->recoderStateChange(VoiceRecoderHandler::Paused);

    // Assert — key change from 078559b7: Paused now disables (was enabled)
    ASSERT_EQ(spy.count(), 1);
    EXPECT_FALSE(spy.takeFirst().at(0).toBool());
    EXPECT_FALSE(TiptapChannelBridge::instance()->m_voicePlaybackAllowed);
}

// ===========================================================================
// voicePlaybackRequested lambda: recording-state guard
// ===========================================================================

TEST(WebEnginePlaybackGuardUT, VoicePlaybackRequested_Idle_AllowsPlayback)
{
    // Arrange
    WebEngineHandler h;
    VoiceRecoderHandler::instance()->m_type = VoiceRecoderHandler::Idle;
    QSignalSpy errorSpy(h.m_voicePlayerHandler, &VoicePlayerHandler::voiceFileError);
    QSignalSpy playingSpy(&h, &WebEngineHandler::playingVoice);
    ASSERT_TRUE(errorSpy.isValid() && playingSpy.isValid());

    // Act — empty json triggers voiceFileError via playVoice -> missing file
    emit TiptapChannelBridge::instance()->voicePlaybackRequested(
        QStringLiteral("{}"), false);
    pumpEvents(50);

    // Assert — guard passed, playVoice was called, voiceFileError emitted
    EXPECT_EQ(errorSpy.count(), 1);
    EXPECT_EQ(playingSpy.count(), 0);
}

TEST(WebEnginePlaybackGuardUT, VoicePlaybackRequested_Recording_BlocksPlayback)
{
    // Arrange
    WebEngineHandler h;
    VoiceRecoderHandler::instance()->m_type = VoiceRecoderHandler::Recording;
    QSignalSpy errorSpy(h.m_voicePlayerHandler, &VoicePlayerHandler::voiceFileError);
    QSignalSpy playingSpy(&h, &WebEngineHandler::playingVoice);
    ASSERT_TRUE(errorSpy.isValid() && playingSpy.isValid());

    // Act
    emit TiptapChannelBridge::instance()->voicePlaybackRequested(
        QStringLiteral("{}"), false);
    pumpEvents(50);

    // Assert — guard blocked playVoice, no error signal, no playing signal
    EXPECT_EQ(errorSpy.count(), 0);
    EXPECT_EQ(playingSpy.count(), 0);

    // Cleanup — restore singleton state
    VoiceRecoderHandler::instance()->m_type = VoiceRecoderHandler::Idle;
}

TEST(WebEnginePlaybackGuardUT, VoicePlaybackRequested_Paused_BlocksPlayback)
{
    // Arrange
    WebEngineHandler h;
    VoiceRecoderHandler::instance()->m_type = VoiceRecoderHandler::Paused;
    QSignalSpy errorSpy(h.m_voicePlayerHandler, &VoicePlayerHandler::voiceFileError);
    QSignalSpy playingSpy(&h, &WebEngineHandler::playingVoice);
    ASSERT_TRUE(errorSpy.isValid() && playingSpy.isValid());

    // Act
    emit TiptapChannelBridge::instance()->voicePlaybackRequested(
        QStringLiteral("{}"), false);
    pumpEvents(50);

    // Assert — guard blocked playVoice, no error signal, no playing signal
    EXPECT_EQ(errorSpy.count(), 0);
    EXPECT_EQ(playingSpy.count(), 0);

    // Cleanup — restore singleton state
    VoiceRecoderHandler::instance()->m_type = VoiceRecoderHandler::Idle;
}
