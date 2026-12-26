#include "app/MainWindow.h"
#include "viewers/office/OfficeDaemon.h"
#include "viewers/office/OfficeViewer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

namespace {

bool createSamplePptx(const QString& outputPath) {
    const QString scriptPath = QStringLiteral(QT_TESTCASE_SOURCEDIR "/make_sample_pptx.py");
    QProcess py;
    py.start(QStringLiteral("python"), {scriptPath, outputPath});
    return py.waitForFinished(10000) && py.exitCode() == 0 && QFileInfo::exists(outputPath);
}

bool createSampleDocx(const QString& outputPath) {
    const QString scriptPath = QStringLiteral(QT_TESTCASE_SOURCEDIR "/make_sample_docx.py");
    QProcess py;
    py.start(QStringLiteral("python"), {scriptPath, outputPath});
    return py.waitForFinished(10000) && py.exitCode() == 0 && QFileInfo::exists(outputPath);
}

} // namespace

class Stage7Tests final : public QObject {
    Q_OBJECT

private slots:
    void reportsClearMessageWhenLibreOfficeMissing() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString pptxPath = tempDir.filePath(QStringLiteral("deck.pptx"));
        QVERIFY(createSamplePptx(pptxPath));

        QuickView::Office::OfficeViewer viewer;
        viewer.setLibreOfficeOverride(tempDir.filePath(QStringLiteral("no_such_soffice.exe")));

        QSignalSpy failSpy(&viewer, &QuickView::IViewer::loadFailed);
        const auto res = viewer.openFile(pptxPath);
        QVERIFY(!res.ok);
        QVERIFY(res.errorMessage.contains(QStringLiteral("LibreOffice"), Qt::CaseInsensitive));
        QCOMPARE(failSpy.count(), 1);
        QVERIFY(viewer.isReadOnly());
    }

    void handlesEmptyAndCorruptPptxGracefully() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString emptyPath = tempDir.filePath(QStringLiteral("empty.pptx"));
        {
            QFile f(emptyPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }

        QuickView::Office::OfficeViewer viewer;
        QVERIFY(!viewer.openFile(emptyPath).ok);
        QVERIFY(!viewer.lastError().isEmpty());
    }

    void convertsUnicodePptxReadOnlyAndCachesForSession() {
        const QString soffice = QuickView::Office::OfficeViewer::findLibreOfficeExecutable();
        if (soffice.isEmpty()) {
            QSKIP("LibreOffice is not installed on this machine; skipping live conversion test.");
        }

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString pptxPath = tempDir.filePath(QString::fromUtf8("презентация_日本語_प्रस्तुति_café.pptx"));
        QVERIFY(createSamplePptx(pptxPath));

        QuickView::MainWindow window;
        QElapsedTimer firstTimer;
        firstTimer.start();
        QVERIFY(window.openFile(pptxPath));
        auto* viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QVERIFY(viewer->isReadOnly());

        const QString tempWorkspace = viewer->tempDirPath();
        QVERIFY(!tempWorkspace.isEmpty());
        QVERIFY(QDir(tempWorkspace).exists());

        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 60000);
        const qint64 firstMs = firstTimer.elapsed();
        QCOMPARE(viewer->pageCount(), 2);

        const QString cachedPdf = QuickView::Office::OfficeDaemon::instance().lookupCachedPdf(pptxPath);
        QVERIFY(!cachedPdf.isEmpty());
        QVERIFY(QFileInfo::exists(cachedPdf));

        // Close and reopen -> viewer pool + session cache hit should be instant.
        window.closeCurrentFile();
        QElapsedTimer hitTimer;
        hitTimer.start();
        QVERIFY(window.openFile(pptxPath));
        viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 10000);
        const qint64 hitMs = hitTimer.elapsed();
        QCOMPARE(viewer->pageCount(), 2);
        qInfo() << "PPTX first convert (daemon startup + convert):" << firstMs << "ms | cache hit:" << hitMs << "ms";

        window.closeCurrentFile();
        QuickView::Office::OfficeDaemon::instance().clearCache();
        QVERIFY(QuickView::Office::OfficeDaemon::instance().lookupCachedPdf(pptxPath).isEmpty());
        QVERIFY(!QFileInfo::exists(cachedPdf));
    }

    void convertsUnicodeDocxReadOnlyAndCachesForSession() {
        const QString soffice = QuickView::Office::OfficeViewer::findLibreOfficeExecutable();
        if (soffice.isEmpty()) {
            QSKIP("LibreOffice is not installed on this machine; skipping live Word conversion test.");
        }

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString docxPath = tempDir.filePath(QString::fromUtf8("документ_日本語_दस्तावेज़_café.docx"));
        QVERIFY(createSampleDocx(docxPath));

        QuickView::MainWindow window;
        QElapsedTimer warmTimer;
        warmTimer.start();
        QVERIFY(window.openFile(docxPath));
        auto* viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QVERIFY(viewer->isReadOnly());

        const QString tempWorkspace = viewer->tempDirPath();
        QVERIFY(!tempWorkspace.isEmpty());
        QVERIFY(QDir(tempWorkspace).exists());

        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 60000);
        const qint64 warmMs = warmTimer.elapsed();
        QCOMPARE(viewer->pageCount(), 2);

        const QString cachedPdf = QuickView::Office::OfficeDaemon::instance().lookupCachedPdf(docxPath);
        QVERIFY(!cachedPdf.isEmpty());
        QVERIFY(QFileInfo::exists(cachedPdf));

        window.closeCurrentFile();
        QElapsedTimer hitTimer;
        hitTimer.start();
        QVERIFY(window.openFile(docxPath));
        viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 10000);
        const qint64 hitMs = hitTimer.elapsed();
        QCOMPARE(viewer->pageCount(), 2);
        qInfo() << "DOCX warm convert:" << warmMs << "ms | cache hit:" << hitMs << "ms";

        window.closeCurrentFile();
        QuickView::Office::OfficeDaemon::instance().clearCache();
        QVERIFY(QuickView::Office::OfficeDaemon::instance().lookupCachedPdf(docxPath).isEmpty());
        QVERIFY(!QFileInfo::exists(cachedPdf));
    }

    void cleanupTestCase() {
        const QString sessionDir = QuickView::Office::OfficeDaemon::instance().sessionCacheDir();
        QuickView::Office::OfficeDaemon::instance().shutdown();
        if (!sessionDir.isEmpty()) {
            QVERIFY(!QDir(sessionDir).exists());
        }
    }
};

QTEST_MAIN(Stage7Tests)
#include "stage7_tests.moc"
