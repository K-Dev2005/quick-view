#include "app/MainWindow.h"
#include "viewers/sheet/SheetModel.h"
#include "viewers/sheet/SheetViewer.h"

#include <QDate>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

#include "xlsxdocument.h"

namespace {

bool createSampleWorkbook(const QString& path) {
    QXlsx::Document xlsx;
    xlsx.addSheet(QStringLiteral("Sales"));
    xlsx.selectSheet(QStringLiteral("Sales"));
    xlsx.write(1, 1, QStringLiteral("Item"));
    xlsx.write(1, 2, QStringLiteral("Amount"));
    xlsx.write(1, 3, QStringLiteral("Date"));
    xlsx.write(2, 1, QString::fromUtf8("Café_日本語"));
    xlsx.write(2, 2, 125.5);
    xlsx.write(2, 3, QDate(2026, 12, 26));
    xlsx.write(3, 1, QStringLiteral("Widget"));
    xlsx.write(3, 2, 74.5);
    xlsx.write(4, 1, QStringLiteral("Total"));
    xlsx.write(4, 2, QStringLiteral("=SUM(B2:B3)"));

    xlsx.addSheet(QStringLiteral("Summary"));
    xlsx.selectSheet(QStringLiteral("Summary"));
    xlsx.write(1, 1, QStringLiteral("Active"));
    xlsx.write(1, 2, true);
    xlsx.write(2, 1, QStringLiteral("Note"));
    xlsx.write(2, 2, QString::fromUtf8("प्रस्तुति_отчет"));

    xlsx.addSheet(QStringLiteral("EmptySheet"));
    return xlsx.saveAs(path);
}

} // namespace

class Stage6Tests final : public QObject {
    Q_OBJECT

private slots:
    void excelColumnNamingIsAccurate() {
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(0), QStringLiteral("A"));
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(25), QStringLiteral("Z"));
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(26), QStringLiteral("AA"));
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(27), QStringLiteral("AB"));
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(701), QStringLiteral("ZZ"));
        QCOMPARE(QuickView::Sheet::SheetModel::excelColumnName(702), QStringLiteral("AAA"));
    }

    void loadsMultiSheetWorkbookOffThreadAndIsReadOnly() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString path = tempDir.filePath(QString::fromUtf8("отчет_日本語_तालिका_résumé.xlsx"));
        QVERIFY(createSampleWorkbook(path));

        QuickView::MainWindow window;
        QVERIFY(window.openFile(path));
        auto* viewer = qobject_cast<QuickView::Sheet::SheetViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);
        QVERIFY(viewer->isReadOnly());

        QTRY_VERIFY_WITH_TIMEOUT(viewer->isLoaded(), 8000);
        QCOMPARE(viewer->sheetCount(), 3);
        QCOMPARE(viewer->sheetNames(), (QStringList{QStringLiteral("Sales"),
                                                    QStringLiteral("Summary"),
                                                    QStringLiteral("EmptySheet")}));

        auto* sales = viewer->sheetModel(0);
        QVERIFY(sales != nullptr);
        QCOMPARE(sales->rowCount(), 4);
        QCOMPARE(sales->columnCount(), 3);
        QCOMPARE(sales->data(sales->index(1, 0)).toString(), QString::fromUtf8("Café_日本語"));
        QCOMPARE(sales->data(sales->index(1, 1)).toString(), QStringLiteral("125.5"));
        QCOMPARE(sales->data(sales->index(1, 2)).toString(), QStringLiteral("2026-12-26"));
        // Verify cells are strictly non-editable
        QVERIFY(!(sales->flags(sales->index(0, 0)) & Qt::ItemIsEditable));
        // Formula metadata preserved
        const auto* totalCell = sales->cellAt(3, 1);
        QVERIFY(totalCell != nullptr);
        QVERIFY(totalCell->formula.contains(QStringLiteral("SUM(B2:B3)")));

        auto* summary = viewer->sheetModel(1);
        QVERIFY(summary != nullptr);
        QCOMPARE(summary->data(summary->index(0, 1)).toString(), QStringLiteral("TRUE"));
        QCOMPARE(summary->data(summary->index(1, 1)).toString(), QString::fromUtf8("प्रस्तुति_отчет"));

        auto* empty = viewer->sheetModel(2);
        QVERIFY(empty != nullptr);
        QCOMPARE(empty->rowCount(), 0);
        QCOMPARE(empty->columnCount(), 0);
    }

    void handlesDamagedEmptyAndEncryptedXlsxGracefully() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        // 1. Corrupt non-zip file
        const QString corruptPath = tempDir.filePath(QStringLiteral("corrupt.xlsx"));
        {
            QFile f(corruptPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("not a zip spreadsheet");
        }
        QuickView::Sheet::SheetViewer viewer;
        QSignalSpy failSpy(&viewer, &QuickView::IViewer::loadFailed);
        QVERIFY(viewer.openFile(corruptPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(failSpy.count(), 1, 5000);
        QVERIFY(!viewer.isLoaded());

        // 2. Empty file
        const QString emptyPath = tempDir.filePath(QStringLiteral("empty.xlsx"));
        {
            QFile f(emptyPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QVERIFY(viewer.openFile(emptyPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(failSpy.count(), 2, 5000);

        // 3. OLE2 magic (password-protected .xlsx or legacy .xls)
        const QString encPath = tempDir.filePath(QStringLiteral("protected.xlsx"));
        {
            QFile f(encPath);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1" "dummy", 13);
        }
        QVERIFY(viewer.openFile(encPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(failSpy.count(), 3, 5000);
        QVERIFY(viewer.lastError().contains(QStringLiteral("password-protected"), Qt::CaseInsensitive));
    }
};

QTEST_MAIN(Stage6Tests)
#include "stage6_tests.moc"
