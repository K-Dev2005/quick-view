#include "app/MainWindow.h"
#include "viewers/IViewer.h"
#include "viewers/ViewerRegistry.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class Stage1Tests final : public QObject {
    Q_OBJECT

private slots:
    void registryMapsAllExpectedExtensions() {
        QuickView::ViewerRegistry registry;

        const QList<QPair<QString, QString>> cases = {
            {"pdf", "pdf"},
            {".PDF", "pdf"},
            {"jpg", "image"},
            {"jpeg", "image"},
            {"PNG", "image"},
            {"webp", "image"},
            {"bmp", "image"},
            {"tif", "image"},
            {"tiff", "image"},
            {"mp4", "video"},
            {"mkv", "video"},
            {"avi", "video"},
            {"mov", "video"},
            {"xlsx", "sheet"},
            {"csv", "sheet"},
            {"CSV", "sheet"},
            {"doc", "office"},
            {"docx", "office"},
            {"ppt", "office"},
            {"pptx", "office"},
        };

        for (const auto& [ext, expectedId] : cases) {
            const auto* entry = registry.findByExtension(ext);
            QVERIFY2(entry != nullptr, qPrintable(QString("Extension not registered: %1").arg(ext)));
            QCOMPARE(entry->id, expectedId);
        }

        QVERIFY(registry.findByExtension("exe") == nullptr);
        QVERIFY(registry.findByExtension("") == nullptr);
    }

    void opensSupportedUnsupportedMissingAndFolderSafely() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString pdfPath = tempDir.filePath(QStringLiteral("sample.pdf"));
        {
            QFile f(pdfPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("%PDF-1.4\n%sample\n");
        }

        const QString unsupportedPath = tempDir.filePath(QStringLiteral("notes.xyz"));
        {
            QFile f(unsupportedPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("hello");
        }

        QuickView::MainWindow window;

        QVERIFY(window.openFile(pdfPath));
        QVERIFY(window.currentViewer() != nullptr);
        QCOMPARE(window.currentViewer()->viewerId(), QStringLiteral("pdf"));
        QVERIFY(window.windowTitle().contains(QStringLiteral("sample.pdf")));

        QVERIFY(window.openFile(unsupportedPath));
        QVERIFY(window.currentViewer() != nullptr);
        QCOMPARE(window.currentViewer()->viewerId(), QStringLiteral("unsupported"));

        QVERIFY(!window.openFile(tempDir.filePath(QStringLiteral("does_not_exist.pdf"))));
        QVERIFY(window.currentViewer() != nullptr);
        QCOMPARE(window.currentViewer()->viewerId(), QStringLiteral("error"));

        QVERIFY(!window.openFile(tempDir.path()));
        QVERIFY(window.currentViewer() != nullptr);
        QCOMPARE(window.currentViewer()->viewerId(), QStringLiteral("error"));

        window.closeCurrentFile();
        QVERIFY(window.currentViewer() == nullptr);
        QCOMPARE(window.currentFilePath(), QString());
    }

    void supportsNonEnglishUnicodeFileNames() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // Japanese, Hindi, German, and emoji-free accented Latin filename
        const QString unicodeName = QString::fromUtf8("документ_日本語_प्रस्तुति_résumé.pdf");
        const QString unicodePath = tempDir.filePath(unicodeName);
        {
            QFile f(unicodePath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("%PDF-1.4\n");
        }

        QuickView::MainWindow window;
        QVERIFY(window.openFile(unicodePath));
        QVERIFY(window.currentViewer() != nullptr);
        QCOMPARE(window.currentViewer()->viewerId(), QStringLiteral("pdf"));
        QVERIFY(window.windowTitle().contains(unicodeName));
    }
};

QTEST_MAIN(Stage1Tests)
#include "stage1_tests.moc"
