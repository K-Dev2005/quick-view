#include "app/MainWindow.h"
#include "viewers/pdf/PdfDocumentWorker.h"
#include "viewers/pdf/PdfViewer.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

namespace {

// Builds a minimal, valid 3-page PDF with real Helvetica text so tests have zero external dependencies.
QByteArray buildSamplePdf(const QStringList& pageTexts) {
    QVector<QByteArray> objects;
    objects.append(QByteArray()); // 1-based placeholder

    auto addObj = [&objects](const QByteArray& body) -> int {
        objects.append(body);
        return static_cast<int>(objects.size()) - 1;
    };

    const int catalogId = addObj({});
    const int pagesId = addObj({});
    const int fontId = addObj("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");

    QList<QByteArray> kidsRefs;
    for (const QString& text : pageTexts) {
        QByteArray escaped = text.toLatin1();
        escaped.replace('\\', "\\\\");
        escaped.replace('(', "\\(");
        escaped.replace(')', "\\)");

        const QByteArray streamData =
            "BT /F1 18 Tf 72 720 Td (" + escaped + ") Tj ET\n";
        const QByteArray contentObj =
            "<< /Length " + QByteArray::number(streamData.size()) + " >>\nstream\n" +
            streamData + "endstream";
        const int contentId = addObj(contentObj);

        const QByteArray pageObj =
            "<< /Type /Page /Parent " + QByteArray::number(pagesId) +
            " 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 " +
            QByteArray::number(fontId) + " 0 R >> >> /Contents " +
            QByteArray::number(contentId) + " 0 R >>";
        const int pageId = addObj(pageObj);
        kidsRefs.append(QByteArray::number(pageId) + " 0 R");
    }

    objects[catalogId] = "<< /Type /Catalog /Pages " + QByteArray::number(pagesId) + " 0 R >>";
    objects[pagesId] = "<< /Type /Pages /Kids [ " + kidsRefs.join(' ') +
                       " ] /Count " + QByteArray::number(pageTexts.size()) + " >>";

    QByteArray pdf = "%PDF-1.4\n";
    QVector<qint64> offsets(objects.size(), 0);
    for (int i = 1; i < objects.size(); ++i) {
        offsets[i] = pdf.size();
        pdf += QByteArray::number(i) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }

    const qint64 xrefOffset = pdf.size();
    pdf += "xref\n0 " + QByteArray::number(objects.size()) + "\n";
    pdf += "0000000000 65535 f \n";
    for (int i = 1; i < objects.size(); ++i) {
        pdf += QByteArray::number(offsets[i]).rightJustified(10, '0') + " 00000 n \n";
    }
    pdf += "trailer\n<< /Size " + QByteArray::number(objects.size()) +
           " /Root " + QByteArray::number(catalogId) + " 0 R >>\n";
    pdf += "startxref\n" + QByteArray::number(xrefOffset) + "\n%%EOF\n";
    return pdf;
}

bool writeBytes(const QString& path, const QByteArray& data) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    return f.write(data) == data.size();
}

} // namespace

class Stage2Tests final : public QObject {
    Q_OBJECT

private slots:
    void opensMultiPagePdfRendersAndSearches() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString pdfPath = tempDir.filePath(QStringLiteral("sample_report.pdf"));
        const QByteArray bytes = buildSamplePdf({
            QStringLiteral("Page One: QuickView Alpha"),
            QStringLiteral("Page Two: SearchTarget Beta SearchTarget"),
            QStringLiteral("Page Three: Gamma Summary")
        });
        QVERIFY(writeBytes(pdfPath, bytes));

        QuickView::Pdf::PdfDocumentWorker worker;
        worker.initialize();

        QSignalSpy openedSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::documentOpened);
        QSignalSpy failedSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::openFailed);
        QSignalSpy renderSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::pageRendered);
        QSignalSpy searchSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::searchFinished);

        worker.openDocument(pdfPath);
        QCOMPARE(failedSpy.count(), 0);
        QCOMPARE(openedSpy.count(), 1);

        const auto info = openedSpy.first().at(1).value<QuickView::Pdf::DocumentInfo>();
        QCOMPARE(info.pageCount, 3);
        QCOMPARE(info.pageSizesPt.size(), 3);

        worker.renderPage(1, 0, 0, 1.0, 1.0, false, worker.currentRenderGeneration());
        QCOMPARE(renderSpy.count(), 1);
        const auto rendered = renderSpy.first().at(0).value<QuickView::Pdf::RenderedPage>();
        QVERIFY(!rendered.image.isNull());
        QVERIFY(rendered.image.width() > 500);
        QVERIFY(rendered.image.height() > 700);

        QVector<QuickView::Pdf::PageSlot> pageSlots;
        for (int i = 0; i < info.pageCount; ++i) {
            pageSlots.append(QuickView::Pdf::PageSlot{i + 1, 0, i, info.pageSizesPt[i]});
        }
        const uint64_t searchId = worker.beginNewSearch();
        worker.searchText(searchId, QStringLiteral("SearchTarget"), pageSlots);
        QCOMPARE(searchSpy.count(), 1);
        const auto search = searchSpy.first().at(0).value<QuickView::Pdf::SearchResult>();
        QVERIFY(!search.cancelled);
        QCOMPARE(search.matches.size(), 2);
        QCOMPARE(search.matches[0].pageIndex, 1);
        QCOMPARE(search.matches[1].pageIndex, 1);
    }

    void handlesDamagedPdfGracefully() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString badPath = tempDir.filePath(QStringLiteral("corrupted.pdf"));
        QVERIFY(writeBytes(badPath, QByteArray("%PDF-1.4\nnot valid pdf data\x00\xff\n")));

        QuickView::Pdf::PdfDocumentWorker worker;
        worker.initialize();
        QSignalSpy openedSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::documentOpened);
        QSignalSpy failedSpy(&worker, &QuickView::Pdf::PdfDocumentWorker::openFailed);

        worker.openDocument(badPath);
        QCOMPARE(openedSpy.count(), 0);
        QCOMPARE(failedSpy.count(), 1);
    }

    void handlesUnicodePdfFilename() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString name = QString::fromUtf8("документ_日本語_प्रस्तुति_résumé.pdf");
        const QString pdfPath = tempDir.filePath(name);
        QVERIFY(writeBytes(pdfPath, buildSamplePdf({QStringLiteral("Unicode Path OK")})));

        QuickView::MainWindow window;
        QVERIFY(window.openFile(pdfPath));
        auto* viewer = qobject_cast<QuickView::Pdf::PdfViewer*>(window.currentViewer());
        QVERIFY(viewer != nullptr);

        QTRY_COMPARE_WITH_TIMEOUT(viewer->pageCount(), 1, 5000);
        viewer->setSearchQuery(QStringLiteral("Unicode"));
        QTRY_COMPARE_WITH_TIMEOUT(viewer->searchMatchCount(), 1, 5000);
    }
};

QTEST_MAIN(Stage2Tests)
#include "stage2_tests.moc"
