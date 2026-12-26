#include "app/MainWindow.h"
#include "viewers/image/ImageViewer.h"

#include <QColor>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest/QtTest>

namespace {

QImage makeTestImage(int w, int h, bool withAlpha = false) {
    QImage img(w, h, withAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    img.fill(withAlpha ? Qt::transparent : Qt::white);
    QPainter p(&img);
    p.fillRect(0, 0, w / 2, h, QColor(220, 50, 50));          // Red left half
    p.fillRect(w / 2, 0, w - w / 2, h / 2, QColor(30, 110, 220)); // Blue top-right
    if (!withAlpha) {
        p.fillRect(w / 2, h / 2, w - w / 2, h - h / 2, QColor(40, 180, 90)); // Green bottom-right
    }
    return img;
}

} // namespace

class Stage3Tests final : public QObject {
    Q_OBJECT

private slots:
    void opensAllRequiredImageFormats() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QList<QPair<QString, QByteArray>> formats = {
            {QStringLiteral("sample.jpg"), QByteArrayLiteral("jpeg")},
            {QStringLiteral("sample.png"), QByteArrayLiteral("png")},
            {QStringLiteral("sample.webp"), QByteArrayLiteral("webp")},
            {QStringLiteral("sample.bmp"), QByteArrayLiteral("bmp")},
            {QStringLiteral("sample.tiff"), QByteArrayLiteral("tiff")},
        };

        const QImage src = makeTestImage(160, 100, false);

        for (const auto& [filename, fmt] : formats) {
            QVERIFY2(QImageWriter::supportedImageFormats().contains(fmt),
                     qPrintable(QStringLiteral("Missing Qt writer plugin for %1").arg(QString::fromLatin1(fmt))));

            const QString path = tempDir.filePath(filename);
            QVERIFY2(src.save(path, fmt.constData()),
                     qPrintable(QStringLiteral("Failed to write sample %1").arg(filename)));

            QuickView::MainWindow window;
            QVERIFY(window.openFile(path));
            auto* viewer = qobject_cast<QuickView::Image::ImageViewer*>(window.currentViewer());
            QVERIFY(viewer != nullptr);

            QTRY_VERIFY_WITH_TIMEOUT(viewer->isLoaded(), 5000);
            QCOMPARE(viewer->imageSize(), QSize(160, 100));
            QVERIFY(!viewer->isModified());
        }
    }

    void rotateCropResizeWithUndoRedo() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString path = tempDir.filePath(QStringLiteral("edit_me.png"));
        const QImage src = makeTestImage(200, 120, false);
        QVERIFY(src.save(path, "png"));

        QuickView::Image::ImageViewer viewer;
        const auto result = viewer.openFile(path);
        QVERIFY(result.ok);
        QTRY_VERIFY_WITH_TIMEOUT(viewer.isLoaded(), 5000);

        QUndoStack* undo = viewer.undoStack();
        QVERIFY(undo != nullptr);
        QVERIFY(!viewer.isModified());

        // Rotate right 90 deg -> 120 x 200
        viewer.rotateRight();
        QCOMPARE(viewer.imageSize(), QSize(120, 200));
        QVERIFY(viewer.isModified());

        // Rotate left 90 deg -> 200 x 120
        viewer.rotateLeft();
        QCOMPARE(viewer.imageSize(), QSize(200, 120));

        // Crop -> 100 x 60
        viewer.applyCropRect(QRect(20, 10, 100, 60));
        QCOMPARE(viewer.imageSize(), QSize(100, 60));

        // Resize -> 50 x 30
        viewer.applyResize(QSize(50, 30));
        QCOMPARE(viewer.imageSize(), QSize(50, 30));

        // Undo resize -> 100 x 60
        undo->undo();
        QCOMPARE(viewer.imageSize(), QSize(100, 60));

        // Undo crop -> 200 x 120
        undo->undo();
        QCOMPARE(viewer.imageSize(), QSize(200, 120));

        // Undo rotate left -> 120 x 200
        undo->undo();
        QCOMPARE(viewer.imageSize(), QSize(120, 200));

        // Undo rotate right -> original 200 x 120 and clean!
        undo->undo();
        QCOMPARE(viewer.imageSize(), QSize(200, 120));
        QVERIFY(!viewer.isModified());

        // Redo all 4 edits
        undo->redo();
        QCOMPARE(viewer.imageSize(), QSize(120, 200));
        undo->redo();
        QCOMPARE(viewer.imageSize(), QSize(200, 120));
        undo->redo();
        QCOMPARE(viewer.imageSize(), QSize(100, 60));
        undo->redo();
        QCOMPARE(viewer.imageSize(), QSize(50, 30));
        QVERIFY(viewer.isModified());
    }

    void convertsAlphaPngToJpgSafelyAndPreservesOriginal() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString srcPath = tempDir.filePath(QStringLiteral("alpha_source.png"));
        const QImage src = makeTestImage(100, 80, true);
        QVERIFY(src.save(srcPath, "png"));
        const QByteArray originalBytes = [&]() {
            QFile f(srcPath);
            if (!f.open(QIODevice::ReadOnly)) {
                return QByteArray();
            }
            return f.readAll();
        }();
        QVERIFY(!originalBytes.isEmpty());

        QuickView::Image::ImageViewer viewer;
        QVERIFY(viewer.openFile(srcPath).ok);
        QTRY_VERIFY_WITH_TIMEOUT(viewer.isLoaded(), 5000);

        const QString jpgOut = tempDir.filePath(QStringLiteral("exported.jpg"));
        QString err;
        QVERIFY2(viewer.exportImageTo(jpgOut, QByteArrayLiteral("jpeg"), 90, &err), qPrintable(err));

        const QImage loadedJpg(jpgOut);
        QVERIFY(!loadedJpg.isNull());
        QCOMPARE(loadedJpg.size(), QSize(100, 80));
        // Transparent bottom-right pixel should be flattened cleanly to white, not black.
        const QColor br = loadedJpg.pixelColor(90, 70);
        QVERIFY(br.red() > 240 && br.green() > 240 && br.blue() > 240);

        // Export to WebP and TIFF as well
        const QString webpOut = tempDir.filePath(QStringLiteral("exported.webp"));
        QVERIFY2(viewer.exportImageTo(webpOut, QByteArrayLiteral("webp"), 85, &err), qPrintable(err));
        QVERIFY(!QImage(webpOut).isNull());

        const QString tiffOut = tempDir.filePath(QStringLiteral("exported.tiff"));
        QVERIFY2(viewer.exportImageTo(tiffOut, QByteArrayLiteral("tiff"), 90, &err), qPrintable(err));
        QVERIFY(!QImage(tiffOut).isNull());

        // Original PNG file must be byte-for-byte untouched!
        QFile fCheck(srcPath);
        QVERIFY(fCheck.open(QIODevice::ReadOnly));
        QCOMPARE(fCheck.readAll(), originalBytes);
    }

    void handlesDamagedImageAndUnicodeFilename() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString badPath = tempDir.filePath(QStringLiteral("broken.png"));
        {
            QFile f(badPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("not a valid png file at all");
        }

        QuickView::Image::ImageViewer badViewer;
        QSignalSpy failSpy(&badViewer, &QuickView::IViewer::loadFailed);
        QVERIFY(badViewer.openFile(badPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(failSpy.count(), 1, 5000);
        QVERIFY(!badViewer.isLoaded());

        const QString unicodePath = tempDir.filePath(QString::fromUtf8("фото_日本語_चित्र_café.png"));
        QVERIFY(makeTestImage(64, 48, false).save(unicodePath, "png"));

        QuickView::MainWindow window;
        QVERIFY(window.openFile(unicodePath));
        auto* viewer = qobject_cast<QuickView::Image::ImageViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(viewer->isLoaded(), 5000);
        QCOMPARE(viewer->imageSize(), QSize(64, 48));
    }
};

QTEST_MAIN(Stage3Tests)
#include "stage3_tests.moc"
