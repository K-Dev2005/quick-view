#pragma once

#include "viewers/IViewer.h"

#include <QMediaPlayer>
#include <QUrl>

class QAudioOutput;
class QLabel;
class QSlider;
class QStackedWidget;
class QToolButton;
class QVideoWidget;

namespace QuickView::Video {

class VideoViewer final : public IViewer {
    Q_OBJECT

public:
    explicit VideoViewer(QWidget* parent = nullptr);
    ~VideoViewer() override;

    [[nodiscard]] QString viewerId() const override { return QStringLiteral("video"); }
    [[nodiscard]] QString displayName() const override { return QStringLiteral("Video"); }
    [[nodiscard]] QStringList supportedExtensions() const override {
        return {QStringLiteral("mp4"), QStringLiteral("mkv"), QStringLiteral("avi"),
                QStringLiteral("mov")};
    }

    [[nodiscard]] LoadResult openFile(const QString& filePath) override;
    void closeFile() override;
    [[nodiscard]] QString currentFilePath() const override { return m_currentFilePath; }
    [[nodiscard]] bool isReadOnly() const override { return true; }
    [[nodiscard]] QWidget* toolbarWidget() override { return m_toolbar; }
    bool handleEscape() override;

    // Controls & test helpers
    void togglePlayPause();
    void play();
    void pause();
    void seekTo(qint64 positionMs);
    void seekRelative(qint64 deltaMs);
    void setVolumePercent(int percent);
    [[nodiscard]] int volumePercent() const;
    void toggleMute();
    [[nodiscard]] bool isMuted() const;
    void setFullScreen(bool enabled);
    [[nodiscard]] bool isFullScreen() const;
    void setAutoPlay(bool autoPlay) { m_autoPlay = autoPlay; }

    [[nodiscard]] QMediaPlayer::PlaybackState playbackState() const;
    [[nodiscard]] QMediaPlayer::MediaStatus mediaStatus() const;
    [[nodiscard]] qint64 positionMs() const;
    [[nodiscard]] qint64 durationMs() const;
    [[nodiscard]] QString lastError() const override { return m_lastError; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onPlaybackStateChanged(QMediaPlayer::PlaybackState state);
    void onMediaStatusChanged(QMediaPlayer::MediaStatus status);
    void onPositionChanged(qint64 position);
    void onDurationChanged(qint64 duration);
    void onErrorOccurred(QMediaPlayer::Error error, const QString& errorString);

private:
    void buildToolbar();
    void buildUi();
    void loadVolumeSettings();
    void saveVolumeSettings() const;
    void updatePlayButton();
    void updateMuteButton();
    void updateTimeLabels(qint64 position, qint64 duration);
    void updateMediaStatusBar();
    void showErrorState(const QString& title, const QString& message);
    static QString formatTime(qint64 ms);

    QString m_currentFilePath;
    QString m_lastError;
    bool m_autoPlay = true;
    bool m_isSeeking = false;
    bool m_hasEmittedLoaded = false;
    bool m_hasEmittedError = false;

    QMediaPlayer* m_player = nullptr;
    QAudioOutput* m_audioOutput = nullptr;

    QWidget* m_toolbar = nullptr;
    QToolButton* m_toolbarPlayBtn = nullptr;
    QToolButton* m_toolbarFullscreenBtn = nullptr;

    QStackedWidget* m_contentStack = nullptr;
    QWidget* m_playerPage = nullptr;
    QVideoWidget* m_videoWidget = nullptr;

    QToolButton* m_playBtn = nullptr;
    QLabel* m_elapsedLabel = nullptr;
    QSlider* m_seekSlider = nullptr;
    QLabel* m_durationLabel = nullptr;
    QToolButton* m_muteBtn = nullptr;
    QSlider* m_volumeSlider = nullptr;
    QToolButton* m_fullscreenBtn = nullptr;

    QWidget* m_messagePage = nullptr;
    QLabel* m_messageTitle = nullptr;
    QLabel* m_messageBody = nullptr;
};

} // namespace QuickView::Video
