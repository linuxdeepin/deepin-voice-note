#include "voice_recoder_handler.h"
#include "ddlog.h"
#include "audio/gstreamrecorder.h"
#include "audio/audio_watcher.h"
#include "common/utils.h"
#include "common/VNoteMainManager.h"
#include <QAudioBuffer>
#include <QTimer>
#include "opsstateinterface.h"
// 条件编译：根据 Qt 版本包含不同的音频设备头文件
#ifdef USE_QT5
#include <QAudioDeviceInfo>
#else
#include <QMediaDevices>
#include <QAudioDevice>
#endif
#include <QDebug>

namespace {
const QString kRnnoiseOutputSourceName = QStringLiteral("effect_output.rnnoise");
const QString kEchoCancelSourceName = QStringLiteral("echo-cancel-source");
} // namespace

VoiceRecoderHandler::VoiceRecoderHandler() {
    qCInfo(voiceNoteLog) << "VoiceRecoderHandler constructor called";
#ifndef USE_QT5
    m_mediaDevices = new QMediaDevices(this);
#endif
    intRecoder();
    initAudioWatcher();
    qCInfo(voiceNoteLog) << "VoiceRecoderHandler constructor finished";
}

VoiceRecoderHandler *VoiceRecoderHandler::instance()
{
    // qInfo() << "VoiceRecoderHandler instance requested";
    static VoiceRecoderHandler voiceHandler;
    return &voiceHandler;
}

VoiceRecoderHandler::RecoderType VoiceRecoderHandler::getRecoderType()
{
    // qInfo() << "Getting recorder type:" << m_type;
    return m_type;
}

void VoiceRecoderHandler::startRecoder()
{
    qCInfo(voiceNoteLog) << "Starting voice recorder";
    if (VNoteMainManager::instance()->isInSearchMode()) {
        qCDebug(voiceNoteLog) << "Cannot start recording while in search mode";
        return;
    }

    // QML 入口会提前拦截这些状态，D-Bus/其他宿主入口也必须遵守同一规则。
    if (OpsStateInterface::instance()->isPlaying()
        || OpsStateInterface::instance()->isVoice2Text()) {
        qCWarning(voiceNoteLog) << "Cannot start recording while playing or converting voice to text";
        return;
    }

    if (m_type != RecoderType::Idle) {
        qCWarning(voiceNoteLog) << "Cannot start recording while recorder is active, state:" << m_type;
        return;
    }

    if (!isRecordDeviceEnabled()) {
        qCWarning(voiceNoteLog) << "Cannot start recording without an enabled audio device";
        emit updateRecordBtnState(false);
        emit recoderStateChange(RecoderType::Idle);
        return;
    }

    qCDebug(voiceNoteLog) << "Starting voice recorder";
    if (!checkVolume()) {
        qCDebug(voiceNoteLog) << "Volume check passed, confirming start";
        confirmStartRecoder();
        emit volumeTooLow(false);
    } else {
        qCWarning(voiceNoteLog) << "Volume too low (less than 20%)";
        emit volumeTooLow(true);
    }
    qCInfo(voiceNoteLog) << "Voice recorder start finished";
}

void VoiceRecoderHandler::stopRecoder()
{
    qCDebug(voiceNoteLog) << "Stopping voice recorder, current file:" << m_recordPath;
    m_audioRecoder->stopRecord();
    if (m_type != RecoderType::Idle) {
        qCInfo(voiceNoteLog) << "Recording finished, duration:" << m_recordMsec << "ms, path:" << m_recordPath;
        emit finishedRecod(m_recordPath, m_recordMsec);
        m_type = RecoderType::Idle;
        OpsStateInterface::instance()->operState(OpsStateInterface::StateRecording, false);
        emit recoderStateChange(m_type);
        // 录音结束后由状态源重新广播录音入口可用性。此前只有 QML
        // 本地重置 title.recorderBtnEnable，容易在 MainWindow.isRecordingAudio
        // 绑定尚未落到子组件时把 Tiptap 按钮同步成 disabled 后不再恢复。
        emit updateRecordBtnState(isRecordDeviceEnabled());
        updateWave(0.0);
    } else {
        qCDebug(voiceNoteLog) << "Recorder already idle";
    }
    qCInfo(voiceNoteLog) << "Voice recorder stop finished";
}

void VoiceRecoderHandler::pauseRecoder()
{
    qCDebug(voiceNoteLog) << "Toggling recorder pause state, current type:" << m_type;
    if (m_type == RecoderType::Recording) {
        qCDebug(voiceNoteLog) << "Pausing recording";
        m_audioRecoder->pauseRecord();
        m_type = RecoderType::Paused;
    } else {
        qCDebug(voiceNoteLog) << "Resuming recording";
        m_audioRecoder->startRecord();
        m_type = RecoderType::Recording;
    }
    qCInfo(voiceNoteLog) << "Recorder state changed to:" << m_type;
    emit recoderStateChange(m_type);
}

void VoiceRecoderHandler::setAudioDevice(const QString &device)
{
    qCInfo(voiceNoteLog) << "Setting audio device to:" << device;
}

void VoiceRecoderHandler::changeMode(const int &mode)
{
    qCInfo(voiceNoteLog) << "Changing mode to:" << mode;
    m_currentMode = mode;
    onAudioDeviceChange(m_currentMode);
    qCInfo(voiceNoteLog) << "Mode change finished";
}

void VoiceRecoderHandler::onDeviceEnableChanged(int mode, bool enabled)
{
    qCInfo(voiceNoteLog) << "Device enable state changed, mode:" << mode << "enabled:" << enabled;
    if (m_currentMode == mode) {
        qCInfo(voiceNoteLog) << "mode is equal to current mode";
        if (!enabled && m_type != RecoderType::Idle) {
            qCInfo(voiceNoteLog) << "Recording device disabled during recording, stopping recorder";
            stopRecoder();
            emit recoderStateChange(RecoderType::Idle);
            updateWave(0.0);
        }
        emit updateRecordBtnState(enabled);
    }
    qCInfo(voiceNoteLog) << "Device enable state change handling finished";
}

void VoiceRecoderHandler::intRecoder()
{
    qCInfo(voiceNoteLog) << "Initializing recorder";
    m_audioRecoder = new GstreamRecorder(this);
    connect(m_audioRecoder, &GstreamRecorder::audioBufferProbed, this, &VoiceRecoderHandler::onAudioBufferProbed);
    connect(m_audioRecoder, &GstreamRecorder::errorMsg, this, [this](const QString &msg) {
        qCWarning(voiceNoteLog) << "Recorder error:" << msg;
        if (m_type != RecoderType::Idle) {
            stopRecoder();
            emit recoderStateChange(RecoderType::Idle);
            updateWave(0.0);
        }
    });
    qCInfo(voiceNoteLog) << "Recorder initialization finished";
}

void VoiceRecoderHandler::initRecordPath()
{
    qCDebug(voiceNoteLog) << "Initializing recording path";
    m_recordDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    m_recordDir += "/voicenote/";
    QDir dir(m_recordDir);
    if (!dir.exists()) {
        qCDebug(voiceNoteLog) << "Creating recording directory:" << m_recordDir;
        dir.mkdir(m_recordDir);
    }
    qCInfo(voiceNoteLog) << "Recording path initialized:" << m_recordDir;
}

void VoiceRecoderHandler::initAudioWatcher()
{
    qCInfo(voiceNoteLog) << "Initializing audio watcher";
    m_audioWatcher = new AudioWatcher(this);
    connect(m_audioWatcher, &AudioWatcher::sigDeviceEnableChanged, this, &VoiceRecoderHandler::onDeviceEnableChanged);
    connect(m_audioWatcher, &AudioWatcher::sigDeviceChange, this, &VoiceRecoderHandler::onAudioDeviceChange);
    connect(m_audioWatcher, &AudioWatcher::sigReduceNoiseChanged, this, &VoiceRecoderHandler::onReduceNoiseChanged);
    qCInfo(voiceNoteLog) << "Audio watcher initialization finished";
}

bool VoiceRecoderHandler::checkVolume()
{
    qCInfo(voiceNoteLog) << "Checking volume for mode:" << m_currentMode;
    double volume = m_audioWatcher->getVolume(
        static_cast<AudioWatcher::AudioMode>(m_currentMode));
    return (volume - 0.2 < 0.0) ? true : false;
}

// 通过脚本获取默认音源输入信息。只有获取的是所给的降噪字段的时候才使用，其他依然走dbus的方式
QString VoiceRecoderHandler::tryGetMicNameFromPactl() const
{
    qCInfo(voiceNoteLog) << "Attempting to get default source via 'pactl get-default-source'";
    QProcess process;
    QString commandOutput;

    qCInfo(voiceNoteLog) << "Attempting to get default source via 'pactl get-default-source'";
    process.start("pactl", QStringList() << "get-default-source");

    if (!process.waitForStarted(500)) {
        qCWarning(voiceNoteLog) << "'pactl get-default-source' failed to start:" << process.errorString()
        << "(Error type: " << process.error() << ")";
        return QString();
    }

    if (!process.waitForFinished(1000)) {
        qCWarning(voiceNoteLog) << "'pactl get-default-source' command timed out. Killing process.";
        process.kill();
        process.waitForFinished(500);
        return QString();
    }

    commandOutput = process.readAllStandardOutput().trimmed();

    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        qCWarning(voiceNoteLog) << "'pactl get-default-source' execution failed.";
        qCWarning(voiceNoteLog) << "  Exit Status:" << process.exitStatus();
        qCWarning(voiceNoteLog) << "  Exit Code  :" << process.exitCode();
        qCWarning(voiceNoteLog) << "  Stdout     :" << commandOutput;
        qCWarning(voiceNoteLog) << "  Stderr     :" << process.readAllStandardError().trimmed();
        return QString();
    }

    if (commandOutput.isEmpty()) {
        qCWarning(voiceNoteLog) << "'pactl get-default-source' returned empty output.";
        return QString();
    }

    if (commandOutput.endsWith(".monitor")) {
        qCWarning(voiceNoteLog) << "Default source from 'pactl get-default-source' is a monitor source ("
                   << commandOutput << "). This is usually not a microphone. Will attempt D-Bus fallback.";
        return QString(); // Returning empty to trigger fallback
    }

    qCInfo(voiceNoteLog) << "Successfully obtained default microphone from 'pactl get-default-source':" << commandOutput;
    return commandOutput;
}

QString VoiceRecoderHandler::getDefaultMicDeviceName() const
{
    qCInfo(voiceNoteLog) << "Getting default mic device name";
    QString defaultName;

    // 只有当m_currentMode是麦克风模式时，才尝试使用pactl获取默认音源
    if (static_cast<AudioWatcher::AudioMode>(m_currentMode) == AudioWatcher::Micphone) {
        defaultName = tryGetMicNameFromPactl();
        if (defaultName == kRnnoiseOutputSourceName) {
            qCInfo(voiceNoteLog) << "Using RNNoise output source:" << defaultName;
            qCInfo(voiceNoteLog) << "Default mic device name retrieval finished";
            return defaultName;
        }

        if (defaultName == kEchoCancelSourceName) {
            qCInfo(voiceNoteLog) << "Default mic device name retrieval finished";
            return defaultName;
        }
    }

    // 否则，回退到使用m_audioWatcher获取设备名称
    defaultName = m_audioWatcher->getDeviceName(static_cast<AudioWatcher::AudioMode>(m_currentMode));
    qCInfo(voiceNoteLog) << "Default mic device name retrieval finished";
    return defaultName;
}

void VoiceRecoderHandler::confirmStartRecoder()
{
    qCDebug(voiceNoteLog) << "Confirming start of recording";
    m_audioRecoder->setDevice(getDefaultMicDeviceName());
    // 将文件名控制更加精细，避免文件名冲突
    QString fileName = QDateTime::currentDateTime().toString("yyyyMMddhhmmsszzz") + ".mp3";

    initRecordPath();
    m_recordMsec = 0;
    m_recordPath = m_recordDir + fileName;
    qCDebug(voiceNoteLog) << "Setting output file:" << m_recordPath;
    m_audioRecoder->setOutputFile(m_recordPath);
    
    bool ret = m_audioRecoder->startRecord();
    if (!ret) {
        qCWarning(voiceNoteLog) << "Failed to start recording";
        // startRecord 失败时 m_type 仍为 Idle，不能依赖 stopRecoder()
        // 发送 Idle 信号，否则 QML 侧的录音界面和按钮会残留在禁用状态。
        m_audioRecoder->stopRecord();
        m_type = RecoderType::Idle;
        OpsStateInterface::instance()->operState(OpsStateInterface::StateRecording, false);
        emit recoderStateChange(m_type);
        emit updateRecordBtnState(isRecordDeviceEnabled());
    } else {
        qCInfo(voiceNoteLog) << "Recording started successfully";
        m_type = RecoderType::Recording;
        OpsStateInterface::instance()->operState(OpsStateInterface::StateRecording, true);
        emit recoderStateChange(m_type);
    }
    qCInfo(voiceNoteLog) << "Recording confirmation finished";
}

void VoiceRecoderHandler::onAudioDeviceChange(int mode)
{
    qCInfo(voiceNoteLog) << "Audio device changed, mode:" << mode;
    // qCritical() << "=== onAudioDeviceChange验证 === 音频设备变化，模式:" << mode;
    // qCritical() << "当前录音状态:" << m_type;
    
    qCDebug(voiceNoteLog) << "Audio device changed, mode:" << mode;
    if (m_currentMode == mode) {
        QString info = m_audioWatcher->getDeviceName(
            static_cast<AudioWatcher::AudioMode>(mode));
        qCInfo(voiceNoteLog) << "Current audio device:" << info;
        
        if (info.isEmpty()) {
            qCWarning(voiceNoteLog) << "No audio device available";
            stopRecoder();
            updateRecordBtnState(false);
            updateWave(0.0);
        } else {
            // AudioWatcher 的 enable 缓存可能在设备刚插入、DBus 状态
            // 尚未完成刷新时短暂为 false；当前设备名存在即说明录音音源
            // 已经可用，统一通过 isRecordDeviceEnabled() 判断。
            bool isEnable = isRecordDeviceEnabled();
            qCDebug(voiceNoteLog) << "Device enabled state:" << isEnable;
            
            // 如果正在录音，需要完全停止录音并通知UI关闭界面
            if (m_type != RecoderType::Idle) {
                stopRecoder();
                emit recoderStateChange(RecoderType::Idle);
            }
            updateRecordBtnState(isEnable);
            // 此时停止也需要将波形曲线归零，否则可能会在停止录制之后，波形曲线依然显示
            updateWave(0.0);
        }
    }
    qCInfo(voiceNoteLog) << "Audio device change handling finished";
}

void VoiceRecoderHandler::onAudioBufferProbed(const QAudioBuffer &buffer)
{
    // qInfo() << "Audio buffer probed";
    qint64 msec = buffer.startTime();
    if (m_recordMsec != msec) {
        m_recordMsec = msec;
        QString strTime = Utils::formatMillisecond(msec, 0);
        // qDebug() << "Recording time updated:" << strTime;
        emit updateRecorderTime(strTime);
        if (msec > (60 * 60 * 1000)) {
            // qInfo() << "Recording reached maximum duration (1 hour), stopping";
            stopRecoder();
        }
    }
    
    qreal maxValue = -100;
    for (int i = 0; i < buffer.frameCount(); i++) {
        qreal averageValue = 0;
        int channel = buffer.format().channelCount();
        for (int j = 0; j < channel; ++j) {
            averageValue += qAbs(qreal(buffer.constData<qint16>()[i * channel + j]));
        }
        averageValue = (averageValue) / channel;
        if (maxValue < averageValue)
            maxValue = averageValue;
    }
    maxValue = maxValue / 10000;
    updateWave(maxValue);
    // qInfo() << "Audio buffer probe handling finished";
}

void VoiceRecoderHandler::onReduceNoiseChanged(bool reduceNoiseChanged)
{

    if (m_type != RecoderType::Idle) {
        stopRecoder();
        emit recoderStateChange(RecoderType::Idle);
        updateWave(0.0);
    }

    QTimer::singleShot(200, this, [this]() {
        const AudioWatcher::AudioMode mode = static_cast<AudioWatcher::AudioMode>(m_currentMode);
        updateRecordBtnState(m_audioWatcher->getDeviceEnable(mode));
    });
}

bool VoiceRecoderHandler::hasAudioOutputDevice()
{
    qCDebug(voiceNoteLog) << "Checking audio output device availability using AudioWatcher";
    return m_audioWatcher ? m_audioWatcher->hasAudioOutputDevice() : false;
}

bool VoiceRecoderHandler::hasAudioInputDevice()
{
    qCDebug(voiceNoteLog) << "Checking audio input device availability using AudioWatcher";
    return m_audioWatcher ? m_audioWatcher->hasAudioInputDevice() : false;
}

bool VoiceRecoderHandler::isRecordDeviceEnabled() const
{
    if (!m_audioWatcher) {
        return false;
    }

    const auto mode = static_cast<AudioWatcher::AudioMode>(m_currentMode);
    if (m_audioWatcher->getDeviceEnable(mode)) {
        return true;
    }

    // 设备刚插入时 CardsWithoutUnavailable 的缓存更新可能晚于默认
    // source 的更新。只要当前录音设备能够解析出有效名称，就不能在
    // UI 和录音入口中提前判定为不可用。后续 DBus 状态同步仍会负责
    // 在设备真正移除/禁用时发送 false。
    return !m_audioWatcher->getDeviceName(mode).isEmpty();
}
