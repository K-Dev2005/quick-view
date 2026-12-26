#include "viewers/video/VideoViewer.h"

#include <QAudioOutput>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMediaMetaData>
#include <QMouseEvent>
#include <QSettings>
#include <QShortcut>
#include <QSize>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVideoWidget>
#include <algorithm>
#include <cmath>

namespace QuickView::Video {

namespace {

// Click anywhere on the seek or volume slider to jump directly to that value.
class JumpSlider final : public QSlider {
public:
    explicit JumpSlider(Qt::Orientation orientation, QWidget* parent = nullptr)
        : QSlider(orientation, parent) {}

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && maximum() > minimum() && width() > 0) {
            const double frac = std::clamp(event->position().x() / static_cast<double>(width()), 0.0, 1.0);
            const int val = minimum() + static_cast<int>(std::round(frac * (maximum() - minimum())));
            setValue(val);
            emit sliderMoved(val);
        }
        QSlider::mousePressEvent(event);
    }
};

} // namespace

VideoViewer::VideoViewer(QWidget* parent)
    : IViewer(parent) {
    m_audioOutput = new QAudioOutput(this);
    m_player = new QMediaPlayer(this);
    m_player->setAudioOutput(m_audioOutput);

    loadVolumeSettings();
    buildToolbar();
    buildUi();
    m_player->setVideoOutput(m_videoWidget);

    connect(m_player, &QMediaPlayer::playbackStateChanged,
            this, &VideoViewer::onPlaybackStateChanged);
    connect(m_player, &QMediaPlayer::mediaStatusChanged,
            this, &VideoViewer::onMediaStatusChanged);
    connect(m_player, &QMediaPlayer::positionChanged,
            this, &VideoViewer::onPositionChanged);
    connect(m_player, &QMediaPlayer::durationChanged,
            this, &VideoViewer::onDurationChanged);
    connect(m_player, &QMediaPlayer::errorOccurred,
            this, &VideoViewer::onErrorOccurred);

    auto* spaceSc = new QShortcut(QKeySequence(Qt::Key_Space), this);
    connect(spaceSc, &QShortcut::activated, this, &VideoViewer::togglePlayPause);

    auto* leftSc = new QShortcut(QKeySequence(Qt::Key_Left), this);
    connect(leftSc, &QShortcut::activated, this, [this]() { seekRelative(-5000); });

    auto* rightSc = new QShortcut(QKeySequence(Qt::Key_Right), this);
    connect(rightSc, &QShortcut::activated, this, [this]() { seekRelative(5000); });

    auto* upSc = new QShortcut(QKeySequence(Qt::Key_Up), this);
    connect(upSc, &QShortcut::activated, this, [this]() { setVolumePercent(volumePercent() + 5); });

    auto* downSc = new QShortcut(QKeySequence(Qt::Key_Down), this);
    connect(downSc, &QShortcut::activated, this, [this]() { setVolumePercent(volumePercent() - 5); });

    auto* muteSc = new QShortcut(QKeySequence(Qt::Key_M), this);
    connect(muteSc, &QShortcut::activated, this, &VideoViewer::toggleMute);

    auto* fsSc = new QShortcut(QKeySequence(Qt::Key_F), this);
    connect(fsSc, &QShortcut::activated, this, [this]() { setFullScreen(!isFullScreen()); });

    auto* f11Sc = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(f11Sc, &QShortcut::activated, this, [this]() { setFullScreen(!isFullScreen()); });

    updatePlayButton();
    updateMuteButton();
}

VideoViewer::~VideoViewer() {
    saveVolumeSettings();
    closeFile();
    if (m_toolbar && !m_toolbar->parent()) {
        delete m_toolbar;
        m_toolbar = nullptr;
    }
}

void VideoViewer::buildToolbar() {
    m_toolbar = new QWidget(this);
    auto* layout = new QHBoxLayout(m_toolbar);
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(6);

    m_toolbarPlayBtn = new QToolButton(m_toolbar);
    m_toolbarPlayBtn->setText(tr("Play"));
    m_toolbarPlayBtn->setToolTip(tr("Play / Pause (Space)"));
    connect(m_toolbarPlayBtn, &QToolButton::clicked, this, &VideoViewer::togglePlayPause);
    layout->addWidget(m_toolbarPlayBtn);

    m_toolbarFullscreenBtn = new QToolButton(m_toolbar);
    m_toolbarFullscreenBtn->setText(tr("Fullscreen"));
    m_toolbarFullscreenBtn->setToolTip(tr("Toggle fullscreen (F / F11 / double-click video)"));
    connect(m_toolbarFullscreenBtn, &QToolButton::clicked, this, [this]() {
        setFullScreen(!isFullScreen());
    });
    layout->addWidget(m_toolbarFullscreenBtn);

    auto* badge = new QLabel(tr("View-only"), m_toolbar);
    badge->setStyleSheet(QStringLiteral("color: #7e8592; font-size: 11px; padding-left: 6px;"));
    layout->addWidget(badge);
}

void VideoViewer::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    // Page 0: Video surface + transport controls bar
    m_playerPage = new QWidget(m_contentStack);
    auto* playerLayout = new QVBoxLayout(m_playerPage);
    playerLayout->setContentsMargins(0, 0, 0, 0);
    playerLayout->setSpacing(0);

    m_videoWidget = new QVideoWidget(m_playerPage);
    m_videoWidget->setStyleSheet(QStringLiteral("background-color: #0f1115;"));
    m_videoWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_videoWidget->setFocusPolicy(Qt::StrongFocus);
    m_videoWidget->installEventFilter(this);
    playerLayout->addWidget(m_videoWidget, 1);

    auto* controlsBar = new QFrame(m_playerPage);
    controlsBar->setObjectName(QStringLiteral("videoControlsBar"));
    auto* controls = new QHBoxLayout(controlsBar);
    controls->setContentsMargins(12, 8, 12, 8);
    controls->setSpacing(8);

    m_playBtn = new QToolButton(controlsBar);
    m_playBtn->setIcon(style()->standardIcon(QStyle::SP_MediaPlay));
    m_playBtn->setToolTip(tr("Play / Pause (Space)"));
    m_playBtn->setAutoRaise(true);
    connect(m_playBtn, &QToolButton::clicked, this, &VideoViewer::togglePlayPause);
    controls->addWidget(m_playBtn);

    m_elapsedLabel = new QLabel(QStringLiteral("00:00"), controlsBar);
    m_elapsedLabel->setMinimumWidth(46);
    m_elapsedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    controls->addWidget(m_elapsedLabel);

    m_seekSlider = new JumpSlider(Qt::Horizontal, controlsBar);
    m_seekSlider->setRange(0, 0);
    m_seekSlider->setTracking(true);
    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() { m_isSeeking = true; });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_isSeeking = false;
        seekTo(m_seekSlider->value());
    });
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_elapsedLabel->setText(formatTime(val));
        if (!m_isSeeking) {
            seekTo(val);
        }
    });
    controls->addWidget(m_seekSlider, 1);

    m_durationLabel = new QLabel(QStringLiteral("00:00"), controlsBar);
    m_durationLabel->setMinimumWidth(46);
    m_durationLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    controls->addWidget(m_durationLabel);

    m_muteBtn = new QToolButton(controlsBar);
    m_muteBtn->setIcon(style()->standardIcon(QStyle::SP_MediaVolume));
    m_muteBtn->setToolTip(tr("Mute / Unmute (M)"));
    m_muteBtn->setAutoRaise(true);
    connect(m_muteBtn, &QToolButton::clicked, this, &VideoViewer::toggleMute);
    controls->addWidget(m_muteBtn);

    m_volumeSlider = new JumpSlider(Qt::Horizontal, controlsBar);
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(volumePercent());
    m_volumeSlider->setFixedWidth(96);
    m_volumeSlider->setToolTip(tr("Volume (Up / Down)"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, &VideoViewer::setVolumePercent);
    controls->addWidget(m_volumeSlider);

    m_fullscreenBtn = new QToolButton(controlsBar);
    m_fullscreenBtn->setText(tr("⛶"));
    m_fullscreenBtn->setToolTip(tr("Fullscreen (F / F11 / Esc to exit)"));
    m_fullscreenBtn->setAutoRaise(true);
    connect(m_fullscreenBtn, &QToolButton::clicked, this, [this]() {
        setFullScreen(!isFullScreen());
    });
    controls->addWidget(m_fullscreenBtn);

    playerLayout->addWidget(controlsBar);
    m_contentStack->addWidget(m_playerPage);

    // Page 1: Error / Unsupported codec card
    m_messagePage = new QWidget(m_contentStack);
    auto* msgOuter = new QVBoxLayout(m_messagePage);
    msgOuter->addStretch(1);
    auto* card = new QFrame(m_messagePage);
    card->setObjectName(QStringLiteral("statusCard"));
    card->setMaximumWidth(540);
    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 28, 28, 28);
    cardLayout->setSpacing(10);
    m_messageTitle = new QLabel(card);
    m_messageTitle->setObjectName(QStringLiteral("statusTitle"));
    m_messageTitle->setWordWrap(true);
    m_messageBody = new QLabel(card);
    m_messageBody->setObjectName(QStringLiteral("statusMessage"));
    m_messageBody->setWordWrap(true);
    cardLayout->addWidget(m_messageTitle);
    cardLayout->addWidget(m_messageBody);
    auto* row = new QHBoxLayout();
    row->addStretch(1);
    row->addWidget(card, 1);
    row->addStretch(1);
    msgOuter->addLayout(row);
    msgOuter->addStretch(1);
    m_contentStack->addWidget(m_messagePage);
}

LoadResult VideoViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The video file could not be found.");
        m_lastError = msg;
        showErrorState(tr("File Not Found"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this video: %1").arg(probe.errorString());
        m_lastError = msg;
        showErrorState(tr("Cannot Read File"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    const qint64 fileSize = probe.size();
    probe.close();

    if (fileSize <= 0) {
        const QString msg = tr("This video file is empty or damaged.");
        m_lastError = msg;
        showErrorState(tr("Cannot Play Video"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    closeFile();

    m_currentFilePath = info.absoluteFilePath();
    m_lastError.clear();
    m_hasEmittedLoaded = false;
    m_hasEmittedError = false;
    m_isSeeking = false;
    m_seekSlider->setRange(0, 0);
    updateTimeLabels(0, 0);

    m_contentStack->setCurrentWidget(m_playerPage);
    m_player->setSource(QUrl::fromLocalFile(m_currentFilePath));
    emit statusMessageChanged(tr("Opening %1…").arg(info.fileName()));

    if (m_autoPlay) {
        m_player->play();
    }

    return LoadResult::success();
}

void VideoViewer::closeFile() {
    if (m_videoWidget && m_videoWidget->isFullScreen()) {
        m_videoWidget->setFullScreen(false);
    }
    if (m_player) {
        m_player->stop();
        m_player->setSource(QUrl());
    }
    m_currentFilePath.clear();
    m_hasEmittedLoaded = false;
    m_hasEmittedError = false;
    m_isSeeking = false;
    if (m_seekSlider) {
        m_seekSlider->setRange(0, 0);
    }
    if (m_elapsedLabel && m_durationLabel) {
        updateTimeLabels(0, 0);
    }
}

bool VideoViewer::handleEscape() {
    if (isFullScreen()) {
        setFullScreen(false);
        return true;
    }
    return false;
}

bool VideoViewer::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_videoWidget) {
        if (event->type() == QEvent::MouseButtonDblClick) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton) {
                setFullScreen(!isFullScreen());
                return true;
            }
        } else if (event->type() == QEvent::KeyPress) {
            auto* ke = static_cast<QKeyEvent*>(event);
            switch (ke->key()) {
            case Qt::Key_Escape:
                if (isFullScreen()) {
                    setFullScreen(false);
                    return true;
                }
                break;
            case Qt::Key_F:
            case Qt::Key_F11:
                setFullScreen(!isFullScreen());
                return true;
            case Qt::Key_Space:
                togglePlayPause();
                return true;
            case Qt::Key_Left:
                seekRelative(-5000);
                return true;
            case Qt::Key_Right:
                seekRelative(5000);
                return true;
            case Qt::Key_Up:
                setVolumePercent(volumePercent() + 5);
                return true;
            case Qt::Key_Down:
                setVolumePercent(volumePercent() - 5);
                return true;
            case Qt::Key_M:
                toggleMute();
                return true;
            default:
                break;
            }
        }
    }
    return IViewer::eventFilter(watched, event);
}

void VideoViewer::togglePlayPause() {
    if (!m_player || m_player->source().isEmpty()) {
        return;
    }
    if (m_player->playbackState() == QMediaPlayer::PlayingState) {
        m_player->pause();
    } else {
        m_player->play();
    }
}

void VideoViewer::play() {
    if (m_player && !m_player->source().isEmpty()) {
        m_player->play();
    }
}

void VideoViewer::pause() {
    if (m_player) {
        m_player->pause();
    }
}

void VideoViewer::seekTo(qint64 positionMs) {
    if (!m_player) {
        return;
    }
    const qint64 dur = m_player->duration();
    const qint64 target = dur > 0 ? std::clamp<qint64>(positionMs, 0, dur) : std::max<qint64>(0, positionMs);
    m_player->setPosition(target);
}

void VideoViewer::seekRelative(qint64 deltaMs) {
    seekTo(positionMs() + deltaMs);
}

void VideoViewer::setVolumePercent(int percent) {
    const int clamped = std::clamp(percent, 0, 100);
    if (m_audioOutput) {
        m_audioOutput->setVolume(clamped / 100.0f);
        if (clamped > 0 && m_audioOutput->isMuted()) {
            m_audioOutput->setMuted(false);
        }
    }
    if (m_volumeSlider && m_volumeSlider->value() != clamped) {
        m_volumeSlider->blockSignals(true);
        m_volumeSlider->setValue(clamped);
        m_volumeSlider->blockSignals(false);
    }
    updateMuteButton();
    saveVolumeSettings();
}

int VideoViewer::volumePercent() const {
    return m_audioOutput ? qRound(m_audioOutput->volume() * 100.0f) : 80;
}

void VideoViewer::toggleMute() {
    if (m_audioOutput) {
        m_audioOutput->setMuted(!m_audioOutput->isMuted());
    }
    updateMuteButton();
    saveVolumeSettings();
}

bool VideoViewer::isMuted() const {
    return m_audioOutput ? m_audioOutput->isMuted() : false;
}

void VideoViewer::setFullScreen(bool enabled) {
    if (m_videoWidget) {
        m_videoWidget->setFullScreen(enabled);
        if (enabled) {
            m_videoWidget->setFocus();
        }
    }
}

bool VideoViewer::isFullScreen() const {
    return m_videoWidget && m_videoWidget->isFullScreen();
}

QMediaPlayer::PlaybackState VideoViewer::playbackState() const {
    return m_player ? m_player->playbackState() : QMediaPlayer::StoppedState;
}

QMediaPlayer::MediaStatus VideoViewer::mediaStatus() const {
    return m_player ? m_player->mediaStatus() : QMediaPlayer::NoMedia;
}

qint64 VideoViewer::positionMs() const {
    return m_player ? m_player->position() : 0;
}

qint64 VideoViewer::durationMs() const {
    return m_player ? m_player->duration() : 0;
}

void VideoViewer::onPlaybackStateChanged(QMediaPlayer::PlaybackState /*state*/) {
    updatePlayButton();
}

void VideoViewer::onMediaStatusChanged(QMediaPlayer::MediaStatus status) {
    if (status == QMediaPlayer::InvalidMedia) {
        if (m_hasEmittedError) {
            return;
        }
        m_hasEmittedError = true;
        if (m_lastError.isEmpty()) {
            m_lastError = tr("This video file appears damaged or uses an unsupported video/audio codec.");
        }
        showErrorState(tr("Cannot Play Video"), m_lastError);
        emit loadFailed(m_currentFilePath, m_lastError);
        emit statusMessageChanged(m_lastError);
        return;
    }

    if ((status == QMediaPlayer::LoadedMedia || status == QMediaPlayer::BufferedMedia) && !m_hasEmittedLoaded) {
        m_hasEmittedLoaded = true;
        updateMediaStatusBar();
        emit fileLoaded(m_currentFilePath);
    }
}

void VideoViewer::onPositionChanged(qint64 position) {
    if (!m_isSeeking) {
        m_seekSlider->setValue(static_cast<int>(std::clamp<qint64>(position, 0, m_seekSlider->maximum())));
        m_elapsedLabel->setText(formatTime(position));
    }
}

void VideoViewer::onDurationChanged(qint64 duration) {
    const int maxVal = static_cast<int>(std::clamp<qint64>(duration, 0, std::numeric_limits<int>::max()));
    m_seekSlider->setRange(0, maxVal);
    updateTimeLabels(m_player->position(), duration);
    if (m_hasEmittedLoaded) {
        updateMediaStatusBar();
    }
}

void VideoViewer::onErrorOccurred(QMediaPlayer::Error error, const QString& errorString) {
    if (error == QMediaPlayer::NoError || m_hasEmittedError) {
        return;
    }
    m_hasEmittedError = true;
    if (isFullScreen()) {
        setFullScreen(false);
    }
    const QString detail = errorString.trimmed().isEmpty()
                               ? tr("The file may be damaged or encoded with an unsupported codec.")
                               : errorString.trimmed();
    m_lastError = detail;
    showErrorState(tr("Cannot Play Video"),
                   tr("%1\n\nPlayback supports MP4, MKV, AVI, and MOV depending on installed codecs.").arg(detail));
    emit loadFailed(m_currentFilePath, detail);
    emit statusMessageChanged(detail);
}

void VideoViewer::loadVolumeSettings() {
    QSettings settings;
    const int vol = settings.value(QStringLiteral("video/volume"), 80).toInt();
    const bool muted = settings.value(QStringLiteral("video/muted"), false).toBool();
    m_audioOutput->setVolume(std::clamp(vol, 0, 100) / 100.0f);
    m_audioOutput->setMuted(muted);
}

void VideoViewer::saveVolumeSettings() const {
    QSettings settings;
    settings.setValue(QStringLiteral("video/volume"), volumePercent());
    settings.setValue(QStringLiteral("video/muted"), isMuted());
}

void VideoViewer::updatePlayButton() {
    const bool playing = m_player && m_player->playbackState() == QMediaPlayer::PlayingState;
    if (m_playBtn) {
        m_playBtn->setIcon(style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    }
    if (m_toolbarPlayBtn) {
        m_toolbarPlayBtn->setText(playing ? tr("Pause") : tr("Play"));
    }
}

void VideoViewer::updateMuteButton() {
    if (!m_muteBtn) {
        return;
    }
    const bool silent = isMuted() || volumePercent() == 0;
    m_muteBtn->setIcon(style()->standardIcon(silent ? QStyle::SP_MediaVolumeMuted : QStyle::SP_MediaVolume));
}

void VideoViewer::updateTimeLabels(qint64 position, qint64 duration) {
    m_elapsedLabel->setText(formatTime(position));
    m_durationLabel->setText(formatTime(duration));
}

void VideoViewer::updateMediaStatusBar() {
    const QFileInfo info(m_currentFilePath);
    QStringList parts;
    parts.append(info.fileName());

    const QSize res = m_player->metaData().value(QMediaMetaData::Resolution).toSize();
    if (res.isValid() && !res.isEmpty()) {
        parts.append(QStringLiteral("%1 × %2").arg(res.width()).arg(res.height()));
    }
    if (m_player->duration() > 0) {
        parts.append(formatTime(m_player->duration()));
    }
    emit statusMessageChanged(parts.join(QStringLiteral("  •  ")));
}

void VideoViewer::showErrorState(const QString& title, const QString& message) {
    m_messageTitle->setText(title);
    m_messageBody->setText(message);
    m_contentStack->setCurrentWidget(m_messagePage);
}

QString VideoViewer::formatTime(qint64 ms) {
    if (ms < 0) ms = 0;
    const qint64 totalSeconds = ms / 1000;
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 seconds = totalSeconds % 60;
    if (hours > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'));
}

} // namespace QuickView::Video
