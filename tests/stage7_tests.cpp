#include "app/MainWindow.h"
#include "viewers/office/OfficeViewer.h"

#include <QDir>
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

    void convertsUnicodePptxReadOnlyAndCleansUpTempDir() {
        const QString soffice = QuickView::Office::OfficeViewer::findLibreOfficeExecutable();
        if (soffice.isEmpty()) {
            QSKIP("LibreOffice is not installed on this machine; skipping live conversion test.");
        }

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString pptxPath = tempDir.filePath(QString::fromUtf8("презентация_日本語_प्रस्तुति_café.pptx"));
        QVERIFY(createSamplePptx(pptxPath));

        QuickView::MainWindow window;
        QVERIFY(window.openFile(pptxPath));
        auto* viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QVERIFY(viewer->isReadOnly());

        const QString tempWorkspace = viewer->tempDirPath();
        QVERIFY(!tempWorkspace.isEmpty());
        QVERIFY(QDir(tempWorkspace).exists());

        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 60000);
        QCOMPARE(viewer->pageCount(), 2);

        // Close file -> temp directory MUST be deleted automatically!
        window.closeCurrentFile();
        QVERIFY(!QDir(tempWorkspace).exists());
    }

    void convertsUnicodeDocxReadOnlyAndCleansUpTempDir() {
        const QString soffice = QuickView::Office::OfficeViewer::findLibreOfficeExecutable();
        if (soffice.isEmpty()) {
            QSKIP("LibreOffice is not installed on this machine; skipping live Word conversion test.");
        }

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString docxPath = tempDir.filePath(QString::fromUtf8("документ_日本語_दस्तावेज़_café.docx"));
        QVERIFY(createSampleDocx(docxPath));

        QuickView::MainWindow window;
        QVERIFY(window.openFile(docxPath));
        auto* viewer = qobject_cast<QuickView::Office::OfficeViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QVERIFY(viewer->isReadOnly());

        const QString tempWorkspace = viewer->tempDirPath();
        QVERIFY(!tempWorkspace.isEmpty());
        QVERIFY(QDir(tempWorkspace).exists());

        QTRY_VERIFY_WITH_TIMEOUT(viewer->isConvertedAndLoaded(), 60000);
        QCOMPARE(viewer->pageCount(), 2);

        window.closeCurrentFile();
        QVERIFY(!QDir(tempWorkspace).exists());
    }
};

QTEST_MAIN(Stage7Tests)
#include "stage7_tests.moc"
