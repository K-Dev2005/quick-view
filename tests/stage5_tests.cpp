#include "app/MainWindow.h"
#include "viewers/video/VideoViewer.h"

#include <QByteArray>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <cstdint>

namespace {

void appendU32(QByteArray& buf, uint32_t v) {
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
    buf.append(static_cast<char>((v >> 16) & 0xFF));
    buf.append(static_cast<char>((v >> 24) & 0xFF));
}

void appendU16(QByteArray& buf, uint16_t v) {
    buf.append(static_cast<char>(v & 0xFF));
    buf.append(static_cast<char>((v >> 8) & 0xFF));
}

QByteArray makeChunk(const char fourcc[4], const QByteArray& payload) {
    QByteArray out;
    out.append(fourcc, 4);
    appendU32(out, static_cast<uint32_t>(payload.size()));
    out.append(payload);
    if (payload.size() & 1) {
        out.append('\0');
    }
    return out;
}

QByteArray makeList(const char type[4], const QByteArray& body) {
    QByteArray payload;
    payload.append(type, 4);
    payload.append(body);
    return makeChunk("LIST", payload);
}

// Builds a minimal, valid uncompressed 24-bit RGB AVI video (2 seconds @ 10 fps, 64x48).
QByteArray buildSampleAvi(int width = 64, int height = 48, int fps = 10, int numFrames = 20) {
    const uint32_t stride = static_cast<uint32_t>((width * 3 + 3) & ~3);
    const uint32_t frameBytes = stride * static_cast<uint32_t>(height);
    const uint32_t usecPerFrame = static_cast<uint32_t>(1000000 / fps);

    // avih (56 bytes)
    QByteArray avih;
    appendU32(avih, usecPerFrame);
    appendU32(avih, frameBytes * fps);
    appendU32(avih, 0);
    appendU32(avih, 0x10); // AVIF_HASINDEX
    appendU32(avih, static_cast<uint32_t>(numFrames));
    appendU32(avih, 0);
    appendU32(avih, 1); // 1 stream
    appendU32(avih, frameBytes);
    appendU32(avih, static_cast<uint32_t>(width));
    appendU32(avih, static_cast<uint32_t>(height));
    avih.append(QByteArray(16, '\0'));

    // strh (56 bytes)
    QByteArray strh;
    strh.append("vids", 4);
    strh.append("DIB ", 4);
    appendU32(strh, 0); // flags
    appendU16(strh, 0); // priority
    appendU16(strh, 0); // language
    appendU32(strh, 0); // initial frames
    appendU32(strh, 1); // scale
    appendU32(strh, static_cast<uint32_t>(fps)); // rate
    appendU32(strh, 0); // start
    appendU32(strh, static_cast<uint32_t>(numFrames)); // length
    appendU32(strh, frameBytes);
    appendU32(strh, 0xFFFFFFFFu); // quality
    appendU32(strh, 0); // sample size
    appendU16(strh, 0); // left
    appendU16(strh, 0); // top
    appendU16(strh, static_cast<uint16_t>(width));
    appendU16(strh, static_cast<uint16_t>(height));

    // strf (BITMAPINFOHEADER, 40 bytes)
    QByteArray strf;
    appendU32(strf, 40);
    appendU32(strf, static_cast<uint32_t>(width));
    appendU32(strf, static_cast<uint32_t>(height));
    appendU16(strf, 1);  // planes
    appendU16(strf, 24); // bitCount
    appendU32(strf, 0);  // BI_RGB
    appendU32(strf, frameBytes);
    appendU32(strf, 0);
    appendU32(strf, 0);
    appendU32(strf, 0);
    appendU32(strf, 0);

    const QByteArray strl = makeList("strl", makeChunk("strh", strh) + makeChunk("strf", strf));
    const QByteArray hdrl = makeList("hdrl", makeChunk("avih", avih) + strl);

    QByteArray moviBody;
    QByteArray idx1;
    uint32_t offset = 4; // relative to 'movi'
    for (int f = 0; f < numFrames; ++f) {
        QByteArray pixels(static_cast<int>(frameBytes), '\0');
        const char b = static_cast<char>((f * 12) & 0xFF);
        const char g = static_cast<char>((255 - f * 10) & 0xFF);
        const char r = static_cast<char>(120);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int p = static_cast<int>(y * stride + x * 3);
                pixels[p] = b;
                pixels[p + 1] = g;
                pixels[p + 2] = r;
            }
        }
        const QByteArray chunk = makeChunk("00db", pixels);
        moviBody.append(chunk);

        idx1.append("00db", 4);
        appendU32(idx1, 0x10); // AVIIF_KEYFRAME
        appendU32(idx1, offset);
        appendU32(idx1, frameBytes);
        offset += static_cast<uint32_t>(chunk.size());
    }

    const QByteArray movi = makeList("movi", moviBody);
    const QByteArray body = QByteArray("AVI ", 4) + hdrl + movi + makeChunk("idx1", idx1);
    return makeChunk("RIFF", body);
}

} // namespace

class Stage5Tests final : public QObject {
    Q_OBJECT

private slots:
    void opensPlaysSeeksAndControlsVolumeOnValidVideo() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString aviPath = tempDir.filePath(QStringLiteral("sample_clip.avi"));
        {
            QFile f(aviPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(buildSampleAvi(64, 48, 10, 20)); // 2.0 seconds
        }

        QuickView::Video::VideoViewer viewer;
        viewer.setAutoPlay(false);
        QSignalSpy loadedSpy(&viewer, &QuickView::IViewer::fileLoaded);
        QSignalSpy failedSpy(&viewer, &QuickView::IViewer::loadFailed);

        QVERIFY(viewer.isReadOnly());
        QVERIFY(viewer.openFile(aviPath).ok);
        QTRY_VERIFY_WITH_TIMEOUT(viewer.durationMs() >= 1800, 8000);
        QCOMPARE(failedSpy.count(), 0);
        QVERIFY(loadedSpy.count() >= 1);

        // Volume & mute controls
        viewer.setVolumePercent(35);
        QCOMPARE(viewer.volumePercent(), 35);
        viewer.toggleMute();
        QVERIFY(viewer.isMuted());
        viewer.toggleMute();
        QVERIFY(!viewer.isMuted());

        // Seek & play/pause
        viewer.play();
        QTRY_COMPARE_WITH_TIMEOUT(viewer.playbackState(), QMediaPlayer::PlayingState, 4000);
        viewer.seekTo(1000);
        viewer.pause();
        QTRY_COMPARE_WITH_TIMEOUT(viewer.playbackState(), QMediaPlayer::PausedState, 4000);

        viewer.closeFile();
        QCOMPARE(viewer.currentFilePath(), QString());
    }

    void handlesDamagedAndEmptyVideoGracefully() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString emptyPath = tempDir.filePath(QStringLiteral("empty.mp4"));
        {
            QFile f(emptyPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }

        QuickView::Video::VideoViewer viewer;
        viewer.setAutoPlay(false);
        QVERIFY(!viewer.openFile(emptyPath).ok);
        QVERIFY(!viewer.lastError().isEmpty());

        const QString corruptPath = tempDir.filePath(QStringLiteral("corrupt.mp4"));
        {
            QFile f(corruptPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("this is not a real mp4 file at all \x00\xff\xfe");
        }

        QSignalSpy failSpy(&viewer, &QuickView::IViewer::loadFailed);
        QVERIFY(viewer.openFile(corruptPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(failSpy.count(), 1, 8000);
    }

    void opensUnicodeVideoFilenameThroughMainWindow() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString path = tempDir.filePath(QString::fromUtf8("видео_日本語_वीडियो_café.avi"));
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(buildSampleAvi(64, 48, 10, 15)); // 1.5 seconds
        }

        QuickView::MainWindow window;
        QVERIFY(window.openFile(path));
        auto* viewer = qobject_cast<QuickView::Video::VideoViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(viewer->durationMs() >= 1300, 8000);
        viewer->pause();
    }
};

QTEST_MAIN(Stage5Tests)
#include "stage5_tests.moc"
