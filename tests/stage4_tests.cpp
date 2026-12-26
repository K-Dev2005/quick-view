#include "viewers/pdf/PdfDocumentWorker.h"
#include "viewers/pdf/PdfViewer.h"

#include <QColor>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUndoStack>
#include <QtTest/QtTest>

namespace {

QByteArray buildSamplePdf(const QStringList& pageTexts) {
    QVector<QByteArray> objects;
    objects.append(QByteArray());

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
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

QByteArray readBytes(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QImage makeSignatureImage() {
    QImage img(200, 80, QImage::Format_ARGB32);
    img.fill(QColor(20, 40, 180)); // Solid blue stamp for deterministic pixel verification
    return img;
}

} // namespace

class Stage4Tests final : public QObject {
    Q_OBJECT

private slots:
    void annotateSignUndoRedoAndExportPreservingOriginal() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString srcPath = tempDir.filePath(QStringLiteral("original.pdf"));
        const QByteArray origBytes = buildSamplePdf({
            QStringLiteral("Page One Alpha"),
            QStringLiteral("Page Two Beta")
        });
        QVERIFY(writeBytes(srcPath, origBytes));

        QuickView::Pdf::PdfViewer viewer;
        QVERIFY(viewer.openFile(srcPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.pageCount(), 2, 5000);
        QVERIFY(!viewer.isModified());

        const int uid0 = viewer.pageSlots()[0].uid;

        // 1. Add highlight near top-left (x: 100..260, y: 120..150 pt)
        viewer.addHighlight(uid0, QRectF(100, 120, 160, 30), QColor(255, 235, 59));
        // 2. Add text note (x: 350, y: 130 pt)
        viewer.addTextNote(uid0, QPointF(350, 130), QStringLiteral("Review this section"));
        // 3. Add signature centered at (200, 400) pt, width 160 x 64 pt
        viewer.addSignature(uid0, QPointF(200, 400), makeSignatureImage(), 160.0);

        QCOMPARE(viewer.annotationCount(), 3);
        QVERIFY(viewer.isModified());

        // Undo all 3 annotations -> back to clean!
        QUndoStack* undo = viewer.undoStack();
        QVERIFY(undo != nullptr);
        undo->undo();
        QCOMPARE(viewer.annotationCount(), 2);
        undo->undo();
        QCOMPARE(viewer.annotationCount(), 1);
        undo->undo();
        QCOMPARE(viewer.annotationCount(), 0);
        QVERIFY(!viewer.isModified());

        // Redo all 3 annotations
        undo->redo();
        undo->redo();
        undo->redo();
        QCOMPARE(viewer.annotationCount(), 3);
        QVERIFY(viewer.isModified());

        // Save As copy — original file MUST remain byte-for-byte untouched!
        const QString outPath = tempDir.filePath(QStringLiteral("annotated_copy.pdf"));
        QVERIFY2(viewer.saveFileAs(outPath), qPrintable(viewer.lastError()));
        QCOMPARE(readBytes(srcPath), origBytes);
        QVERIFY(!viewer.isModified());

        // Re-open exported PDF in MuPDF worker and render page 0 to verify pixel coordinates!
        QuickView::Pdf::PdfDocumentWorker checkWorker;
        checkWorker.initialize();
        QSignalSpy openSpy(&checkWorker, &QuickView::Pdf::PdfDocumentWorker::documentOpened);
        QSignalSpy renderSpy(&checkWorker, &QuickView::Pdf::PdfDocumentWorker::pageRendered);

        checkWorker.openDocument(outPath);
        QCOMPARE(openSpy.count(), 1);
        const auto info = openSpy.first().at(1).value<QuickView::Pdf::DocumentInfo>();
        QCOMPARE(info.pageCount, 2);

        // Render at zoom = 0.75 so 1 px = 1 PDF point (96/72 * 0.75 = 1.0)!
        checkWorker.renderPage(1, 0, 0, 0.75, 1.0, false, checkWorker.currentRenderGeneration());
        QCOMPARE(renderSpy.count(), 1);
        const QImage rendered = renderSpy.first().at(0).value<QuickView::Pdf::RenderedPage>().image;
        QVERIFY(!rendered.isNull());

        // Highlight region (100..260, 120..150) should be visibly tinted yellow (R,G high, B noticeably lower than 255)
        const QColor hlPx = rendered.pixelColor(180, 135);
        QVERIFY2(hlPx.blue() < 220 && hlPx.red() > 220 && hlPx.green() > 200,
                 qPrintable(QStringLiteral("Unexpected highlight pixel RGB(%1,%2,%3)")
                                .arg(hlPx.red()).arg(hlPx.green()).arg(hlPx.blue())));

        // Signature region (120..280, 368..432) should contain strong blue stamp pixels
        const QColor sigPx = rendered.pixelColor(200, 400);
        QVERIFY2(sigPx.blue() > 130 && sigPx.red() < 100,
                 qPrintable(QStringLiteral("Unexpected signature pixel RGB(%1,%2,%3)")
                                .arg(sigPx.red()).arg(sigPx.green()).arg(sigPx.blue())));
    }

    void reorderDeleteMergeUndoRedoAndInPlaceOverwrite() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString docA = tempDir.filePath(QStringLiteral("docA.pdf"));
        const QString docB = tempDir.filePath(QStringLiteral("docB_日本語.pdf"));
        QVERIFY(writeBytes(docA, buildSamplePdf({QStringLiteral("AlphaPage"), QStringLiteral("BetaPage")})));
        QVERIFY(writeBytes(docB, buildSamplePdf({QStringLiteral("GammaPage"), QStringLiteral("DeltaPage")})));

        QuickView::Pdf::PdfViewer viewer;
        QVERIFY(viewer.openFile(docA).ok);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.pageCount(), 2, 5000);

        // Merge docB (inserts after currentPage=0 -> [Alpha, Gamma, Delta, Beta])
        viewer.mergePdfFromPath(docB);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.pageCount(), 4, 5000);
        QVERIFY(viewer.isModified());

        // Move index 1 (Gamma) to index 0 -> [Gamma, Alpha, Delta, Beta]
        viewer.movePage(1, 0);
        // Delete index 2 (Delta) -> [Gamma, Alpha, Beta]
        viewer.deletePage(2);
        QCOMPARE(viewer.pageCount(), 3);

        // Undo delete, reorder, merge -> back to 2 original pages & clean!
        viewer.undoStack()->undo();
        QCOMPARE(viewer.pageCount(), 4);
        viewer.undoStack()->undo();
        viewer.undoStack()->undo();
        QCOMPARE(viewer.pageCount(), 2);
        QVERIFY(!viewer.isModified());

        // Redo all 3 operations -> [Gamma, Alpha, Beta]
        viewer.undoStack()->redo();
        viewer.undoStack()->redo();
        viewer.undoStack()->redo();
        QCOMPARE(viewer.pageCount(), 3);

        // Save in-place (releases Windows file lock, replaces atomically, reopens cleanly!)
        QVERIFY2(viewer.saveFile(), qPrintable(viewer.lastError()));
        QCOMPARE(viewer.pageCount(), 3);
        QVERIFY(!viewer.isModified());

        // Search reopened saved file: GammaPage must be on page index 0, AlphaPage on 1, BetaPage on 2!
        viewer.setSearchQuery(QStringLiteral("GammaPage"));
        QTRY_COMPARE_WITH_TIMEOUT(viewer.searchMatchCount(), 1, 5000);

        QuickView::Pdf::PdfDocumentWorker checkWorker;
        checkWorker.initialize();
        QSignalSpy openSpy(&checkWorker, &QuickView::Pdf::PdfDocumentWorker::documentOpened);
        QSignalSpy searchSpy(&checkWorker, &QuickView::Pdf::PdfDocumentWorker::searchFinished);
        checkWorker.openDocument(docA);
        QCOMPARE(openSpy.count(), 1);
        const auto info = openSpy.first().at(1).value<QuickView::Pdf::DocumentInfo>();
        QCOMPARE(info.pageCount, 3);

        QVector<QuickView::Pdf::PageSlot> pageSlots;
        for (int i = 0; i < info.pageCount; ++i) {
            pageSlots.append(QuickView::Pdf::PageSlot{i + 1, 0, i, info.pageSizesPt[i]});
        }
        checkWorker.searchText(checkWorker.beginNewSearch(), QStringLiteral("GammaPage"), pageSlots);
        QCOMPARE(searchSpy.first().at(0).value<QuickView::Pdf::SearchResult>().matches[0].pageIndex, 0);

        checkWorker.searchText(checkWorker.beginNewSearch(), QStringLiteral("AlphaPage"), pageSlots);
        QCOMPARE(searchSpy.last().at(0).value<QuickView::Pdf::SearchResult>().matches[0].pageIndex, 1);

        checkWorker.searchText(checkWorker.beginNewSearch(), QStringLiteral("BetaPage"), pageSlots);
        QCOMPARE(searchSpy.last().at(0).value<QuickView::Pdf::SearchResult>().matches[0].pageIndex, 2);
    }

    void readOnlyModeBlocksEdits() {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());

        const QString srcPath = tempDir.filePath(QStringLiteral("slides.pdf"));
        QVERIFY(writeBytes(srcPath, buildSamplePdf({QStringLiteral("Slide 1")})));

        QuickView::Pdf::PdfViewer viewer;
        viewer.setReadOnlyMode(true);
        QVERIFY(viewer.openFile(srcPath).ok);
        QTRY_COMPARE_WITH_TIMEOUT(viewer.pageCount(), 1, 5000);
        QVERIFY(viewer.isReadOnly());

        const int uid = viewer.pageSlots()[0].uid;
        viewer.addHighlight(uid, QRectF(10, 10, 50, 20));
        viewer.addTextNote(uid, QPointF(20, 20), QStringLiteral("Should be blocked"));
        QCOMPARE(viewer.annotationCount(), 0);
        QVERIFY(!viewer.isModified());
    }
};

QTEST_MAIN(Stage4Tests)
#include "stage4_tests.moc"
