#include "viewers/sheet/SheetViewer.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCache>
#include <QClipboard>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMetaObject>
#include <QPointer>
#include <QStackedWidget>
#include <QStringDecoder>
#include <QTabWidget>
#include <QTableView>
#include <QThreadPool>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <set>

#include "xlsxdocument.h"
#include "xlsxworksheet.h"
#include "xlsxcell.h"
#include "xlsxcellrange.h"
#include "xlsxformat.h"
#include "xlsxcellformula.h"

namespace QuickView::Sheet {

namespace {

constexpr int kMaxDisplayRows = 100000;
constexpr int kMaxDisplayCols = 512;
constexpr int kMaxSheetCacheEntries = 12;

QCache<QString, WorkbookData>& sheetCache() {
    static QCache<QString, WorkbookData> s_cache(kMaxSheetCacheEntries);
    return s_cache;
}

QString makeSheetCacheKey(const QString& filePath) {
    const QFileInfo fi(filePath);
    if (!fi.exists()) {
        return {};
    }
    return QStringLiteral("%1|%2|%3")
        .arg(fi.absoluteFilePath().toLower())
        .arg(fi.size())
        .arg(fi.lastModified().toMSecsSinceEpoch());
}

QString formatCellValue(const std::shared_ptr<QXlsx::Cell>& cell, bool& outIsNumeric) {
    outIsNumeric = false;
    if (!cell) {
        return {};
    }

    const QVariant val = cell->readValue();
    if (!val.isValid() || val.isNull()) {
        return {};
    }

    if (cell->isDateTime()) {
        const QVariant dtVar = cell->dateTime();
        if (dtVar.typeId() == QMetaType::QDate) {
            return dtVar.toDate().toString(Qt::ISODate);
        }
        if (dtVar.typeId() == QMetaType::QTime) {
            return dtVar.toTime().toString(QStringLiteral("HH:mm:ss"));
        }
        if (dtVar.typeId() == QMetaType::QDateTime) {
            const QDateTime dt = dtVar.toDateTime();
            return dt.time() == QTime(0, 0)
                       ? dt.date().toString(Qt::ISODate)
                       : dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        }
    }

    switch (cell->cellType()) {
    case QXlsx::Cell::NumberType:
        outIsNumeric = true;
        if (val.typeId() == QMetaType::Double || val.typeId() == QMetaType::Float) {
            const double d = val.toDouble();
            if (std::isfinite(d) && std::floor(d) == d && std::abs(d) < 1e12) {
                return QString::number(static_cast<qlonglong>(d));
            }
            return QString::number(d, 'g', 12);
        }
        return val.toString();
    case QXlsx::Cell::BooleanType:
        return val.toBool() ? QStringLiteral("TRUE") : QStringLiteral("FALSE");
    default:
        return val.toString();
    }
}

} // namespace

SheetViewer::SheetViewer(QWidget* parent)
    : IViewer(parent)
    , m_loadGeneration(std::make_shared<std::atomic<uint64_t>>(0)) {
    buildToolbar();
    buildUi();
}

SheetViewer::~SheetViewer() {
    closeFile();
    if (m_toolbar && !m_toolbar->parent()) {
        delete m_toolbar;
        m_toolbar = nullptr;
    }
}

void SheetViewer::buildToolbar() {
    m_toolbar = new QWidget(this);
    auto* layout = new QHBoxLayout(m_toolbar);
    layout->setContentsMargins(6, 0, 6, 0);
    layout->setSpacing(6);

    m_copyBtn = new QToolButton(m_toolbar);
    m_copyBtn->setText(tr("Copy"));
    m_copyBtn->setToolTip(tr("Copy selected cells as tab-separated text (Ctrl+C)"));
    m_copyBtn->setEnabled(false);
    connect(m_copyBtn, &QToolButton::clicked, this, &SheetViewer::copySelectionToClipboard);
    layout->addWidget(m_copyBtn);

    m_fitColsBtn = new QToolButton(m_toolbar);
    m_fitColsBtn->setText(tr("Fit Columns"));
    m_fitColsBtn->setToolTip(tr("Auto-size visible columns to content"));
    m_fitColsBtn->setEnabled(false);
    connect(m_fitColsBtn, &QToolButton::clicked, this, &SheetViewer::autoFitCurrentColumns);
    layout->addWidget(m_fitColsBtn);

    m_sheetCountLabel = new QLabel(m_toolbar);
    m_sheetCountLabel->setStyleSheet(QStringLiteral("color: #7e8592; font-size: 11px; padding-left: 6px;"));
    layout->addWidget(m_sheetCountLabel);
}

void SheetViewer::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    m_contentStack = new QStackedWidget(this);
    root->addWidget(m_contentStack, 1);

    // Page 0: Formula readout bar + bottom sheet tabs
    m_workbookPage = new QWidget(m_contentStack);
    auto* wbLayout = new QVBoxLayout(m_workbookPage);
    wbLayout->setContentsMargins(0, 0, 0, 0);
    wbLayout->setSpacing(0);

    auto* formulaBar = new QFrame(m_workbookPage);
    formulaBar->setFrameShape(QFrame::NoFrame);
    auto* fbLayout = new QHBoxLayout(formulaBar);
    fbLayout->setContentsMargins(8, 4, 8, 4);
    fbLayout->setSpacing(6);

    m_cellRefLabel = new QLabel(QStringLiteral("—"), formulaBar);
    m_cellRefLabel->setMinimumWidth(46);
    m_cellRefLabel->setAlignment(Qt::AlignCenter);
    m_cellRefLabel->setStyleSheet(QStringLiteral("font-weight: 600; font-size: 12px;"));
    fbLayout->addWidget(m_cellRefLabel);

    auto* fxLabel = new QLabel(QStringLiteral("fx"), formulaBar);
    fxLabel->setStyleSheet(QStringLiteral("color: #7e8592; font-style: italic; font-weight: 600;"));
    fbLayout->addWidget(fxLabel);

    m_formulaReadout = new QLineEdit(formulaBar);
    m_formulaReadout->setReadOnly(true);
    m_formulaReadout->setPlaceholderText(tr("Select a cell to inspect its value or formula (read-only)"));
    fbLayout->addWidget(m_formulaReadout, 1);

    wbLayout->addWidget(formulaBar);

    m_tabWidget = new QTabWidget(m_workbookPage);
    m_tabWidget->setTabPosition(QTabWidget::South);
    m_tabWidget->setDocumentMode(true);
    connect(m_tabWidget, &QTabWidget::currentChanged, this, &SheetViewer::onCurrentSheetChanged);
    wbLayout->addWidget(m_tabWidget, 1);

    m_contentStack->addWidget(m_workbookPage);

    // Page 1: Loading / Error card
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

WorkbookData SheetViewer::loadCsvBlocking(const QString& filePath) {
    WorkbookData out;
    out.filePath = filePath;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        out.errorMessage = QObject::tr("Unable to read CSV file: %1").arg(file.errorString());
        return out;
    }

    const QByteArray raw = file.readAll();
    file.close();
    if (raw.isEmpty()) {
        out.errorMessage = QObject::tr("This CSV file is empty.");
        return out;
    }

    // Decode UTF-8 (stripping BOM if present); fall back cleanly to Latin-1 if invalid UTF-8 bytes exist.
    QByteArray payload = raw;
    if (payload.startsWith("\xEF\xBB\xBF")) {
        payload.remove(0, 3);
    }
    QStringDecoder utf8Decoder(QStringDecoder::Utf8);
    QString text = utf8Decoder.decode(payload);
    if (utf8Decoder.hasError()) {
        text = QString::fromLatin1(payload);
    }

    // RFC 4180 parser: supports quoted fields, commas inside quotes, embedded newlines, and escaped "".
    SheetData sheet;
    sheet.name = QFileInfo(filePath).completeBaseName();
    if (sheet.name.isEmpty()) {
        sheet.name = QStringLiteral("CSV");
    }

    int row = 0;
    int col = 0;
    int maxUsedRow = 0;
    int maxUsedCol = 0;
    QString field;
    bool inQuotes = false;
    bool fieldStarted = false;
    const QLocale cLocale = QLocale::c();

    auto commitCell = [&]() {
        if (row >= kMaxDisplayRows || col >= kMaxDisplayCols) {
            sheet.truncated = true;
        } else if (!field.isEmpty()) {
            bool isNum = false;
            (void)cLocale.toDouble(field.trimmed(), &isNum);
            SheetCell entry;
            entry.displayText = field;
            entry.isNumeric = isNum;
            entry.isBold = (row == 0); // Subtle bold header row for CSV readability
            sheet.cells.insert(SheetData::makeKey(row, col), std::move(entry));
            maxUsedRow = std::max(maxUsedRow, row + 1);
            maxUsedCol = std::max(maxUsedCol, col + 1);
        }
        field.clear();
        fieldStarted = false;
    };

    const qsizetype n = text.size();
    for (qsizetype i = 0; i < n; ++i) {
        const QChar ch = text[i];
        if (inQuotes) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < n && text[i + 1] == QLatin1Char('"')) {
                    field.append(QLatin1Char('"'));
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field.append(ch);
            }
            continue;
        }

        if (ch == QLatin1Char('"') && !fieldStarted) {
            inQuotes = true;
            fieldStarted = true;
        } else if (ch == QLatin1Char(',')) {
            commitCell();
            ++col;
        } else if (ch == QLatin1Char('\r')) {
            commitCell();
            if (i + 1 < n && text[i + 1] == QLatin1Char('\n')) {
                ++i;
            }
            ++row;
            col = 0;
        } else if (ch == QLatin1Char('\n')) {
            commitCell();
            ++row;
            col = 0;
        } else {
            field.append(ch);
            fieldStarted = true;
        }
    }

    // Flush trailing field if the file didn't end cleanly with a newline.
    if (fieldStarted || !field.isEmpty() || col > 0) {
        commitCell();
    }

    sheet.rowCount = maxUsedRow;
    sheet.colCount = maxUsedCol;
    out.sheets.append(std::move(sheet));
    return out;
}

WorkbookData SheetViewer::loadWorkbookBlocking(const QString& filePath) {
    if (QFileInfo(filePath).suffix().compare(QLatin1String("csv"), Qt::CaseInsensitive) == 0) {
        return loadCsvBlocking(filePath);
    }

    WorkbookData out;
    out.filePath = filePath;

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        out.errorMessage = QObject::tr("Unable to read spreadsheet: %1").arg(probe.errorString());
        return out;
    }
    const qint64 size = probe.size();
    const QByteArray magic = probe.read(8);
    probe.close();

    if (size <= 0) {
        out.errorMessage = QObject::tr("This spreadsheet file is empty or damaged.");
        return out;
    }

    // Detect OLE2 compound header (password-protected .xlsx or legacy binary .xls).
    static const QByteArray kOleMagic("\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8);
    if (magic == kOleMagic) {
        out.errorMessage = QObject::tr(
            "This file appears to be password-protected or saved in an older binary Excel format (.xls). "
            "QuickGlance supports unencrypted .xlsx spreadsheets."
        );
        return out;
    }

    if (!magic.startsWith("PK")) {
        out.errorMessage = QObject::tr("This file is damaged or is not a valid .xlsx spreadsheet.");
        return out;
    }

    QXlsx::Document doc(filePath);
    if (!doc.load()) {
        out.errorMessage = QObject::tr("Could not parse this .xlsx file. It may be damaged or incomplete.");
        return out;
    }

    const QStringList names = doc.sheetNames();
    if (names.isEmpty()) {
        out.errorMessage = QObject::tr("This spreadsheet contains no worksheets.");
        return out;
    }

    out.sheets.reserve(names.size());
    for (const QString& name : names) {
        SheetData sheet;
        sheet.name = name;

        doc.selectSheet(name);
        QXlsx::Worksheet* ws = doc.currentWorksheet();
        if (!ws) {
            out.sheets.append(std::move(sheet));
            continue;
        }

        const QXlsx::CellRange dim = ws->dimension();
        if (!dim.isValid()) {
            out.sheets.append(std::move(sheet));
            continue;
        }

        const int firstRow = std::max(1, dim.firstRow());
        const int lastRow = std::min(dim.lastRow(), kMaxDisplayRows);
        const int firstCol = std::max(1, dim.firstColumn());
        const int lastCol = std::min(dim.lastColumn(), kMaxDisplayCols);

        if (dim.lastRow() > kMaxDisplayRows || dim.lastColumn() > kMaxDisplayCols) {
            sheet.truncated = true;
        }

        // Read actual populated cells directly so giant sparse dimensions stay tiny and fast.
        int maxUsedRow = 0;
        int maxUsedCol = 0;

        for (int r = firstRow; r <= lastRow; ++r) {
            int maxColInRow = lastCol;
            for (int c = firstCol; c <= maxColInRow; ++c) {
                auto cell = ws->cellAt(r, c);
                if (!cell) {
                    continue;
                }

                bool isNumeric = false;
                const QString text = formatCellValue(cell, isNumeric);
                const QString formula = cell->hasFormula() ? cell->formula().formulaText() : QString();
                if (text.isEmpty() && formula.isEmpty()) {
                    continue;
                }

                SheetCell entry;
                entry.displayText = text;
                entry.formula = formula;
                entry.isNumeric = isNumeric;

                const QXlsx::Format fmt = cell->format();
                if (fmt.isValid()) {
                    entry.isBold = fmt.fontBold();
                    const QColor bg = fmt.patternBackgroundColor();
                    if (bg.isValid() && bg != Qt::transparent && bg != QColor(0, 0, 0, 0)) {
                        entry.background = bg;
                    }
                    const QColor fg = fmt.fontColor();
                    if (fg.isValid() && fg != Qt::transparent && fg != QColor(0, 0, 0, 0)) {
                        entry.foreground = fg;
                    }
                }

                sheet.cells.insert(SheetData::makeKey(r - 1, c - 1), std::move(entry));
                maxUsedRow = std::max(maxUsedRow, r);
                maxUsedCol = std::max(maxUsedCol, c);
            }
        }

        sheet.rowCount = maxUsedRow;
        sheet.colCount = maxUsedCol;
        out.sheets.append(std::move(sheet));
    }

    return out;
}

LoadResult SheetViewer::openFile(const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        const QString msg = tr("The spreadsheet file could not be found.");
        m_lastError = msg;
        showErrorState(tr("File Not Found"), msg);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    closeFile();

    m_currentFilePath = info.absoluteFilePath();
    m_lastError.clear();
    m_loaded = false;

    // Instant cache hit if this exact spreadsheet was previewed recently.
    const QString cacheKey = makeSheetCacheKey(m_currentFilePath);
    if (!cacheKey.isEmpty()) {
        if (const auto* cached = sheetCache().object(cacheKey)) {
            const uint64_t generation = m_loadGeneration->fetch_add(1, std::memory_order_relaxed) + 1;
            onWorkbookLoaded(generation, *cached);
            return LoadResult::success();
        }
    }

    m_messageTitle->setText(tr("Opening Spreadsheet…"));
    m_messageBody->setText(info.fileName());
    m_contentStack->setCurrentWidget(m_messagePage);
    emit statusMessageChanged(tr("Loading %1…").arg(info.fileName()));

    const uint64_t generation = m_loadGeneration->fetch_add(1, std::memory_order_relaxed) + 1;
    const QString absPath = m_currentFilePath;
    QPointer<SheetViewer> self(this);
    auto genToken = m_loadGeneration;

    QThreadPool::globalInstance()->start([self, genToken, generation, absPath]() {
        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }
        WorkbookData workbook = loadWorkbookBlocking(absPath);
        if (generation != genToken->load(std::memory_order_relaxed)) {
            return;
        }
        if (QCoreApplication* app = QCoreApplication::instance()) {
            QMetaObject::invokeMethod(
                app,
                [self, generation, loaded = std::move(workbook)]() mutable {
                    if (self) {
                        self->onWorkbookLoaded(generation, std::move(loaded));
                    }
                },
                Qt::QueuedConnection
            );
        }
    });

    return LoadResult::success();
}

void SheetViewer::onWorkbookLoaded(uint64_t generation, WorkbookData workbook) {
    if (generation != m_loadGeneration->load(std::memory_order_relaxed) || workbook.filePath != m_currentFilePath) {
        return;
    }

    if (!workbook.errorMessage.isEmpty()) {
        m_lastError = workbook.errorMessage;
        showErrorState(tr("Cannot Open Spreadsheet"), workbook.errorMessage);
        emit loadFailed(m_currentFilePath, workbook.errorMessage);
        emit statusMessageChanged(workbook.errorMessage);
        return;
    }

    // Store successful parse in bounded LRU cache (small memory cost, instant re-preview).
    const QString cacheKey = makeSheetCacheKey(workbook.filePath);
    if (!cacheKey.isEmpty() && !sheetCache().contains(cacheKey)) {
        sheetCache().insert(cacheKey, new WorkbookData(workbook), 1);
    }

    m_tabWidget->blockSignals(true);
    while (m_tabWidget->count() > 0) {
        QWidget* w = m_tabWidget->widget(0);
        m_tabWidget->removeTab(0);
        delete w;
    }

    for (SheetData& sheet : workbook.sheets) {
        auto* table = new QTableView(m_tabWidget);
        auto* model = new SheetModel(std::move(sheet), table);
        table->setModel(model);
        table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        table->setSelectionBehavior(QAbstractItemView::SelectItems);
        table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        table->setAlternatingRowColors(true);
        table->setWordWrap(false);
        table->verticalHeader()->setDefaultSectionSize(24);
        table->horizontalHeader()->setDefaultSectionSize(110);
        table->horizontalHeader()->setMinimumSectionSize(44);
        table->horizontalHeader()->setStretchLastSection(false);
        table->installEventFilter(this);

        // Size columns cleanly from the first 100 rows without slowing down huge sheets.
        const int colCount = model->columnCount();
        const int sampleRows = std::min(100, model->rowCount());
        const QFontMetrics fm = table->fontMetrics();
        for (int c = 0; c < colCount; ++c) {
            int width = fm.horizontalAdvance(SheetModel::excelColumnName(c)) + 28;
            for (int r = 0; r < sampleRows; ++r) {
                if (const SheetCell* cell = model->cellAt(r, c)) {
                    width = std::max(width, fm.horizontalAdvance(cell->displayText) + 22);
                }
            }
            table->setColumnWidth(c, std::clamp(width, 64, 320));
        }

        connect(table->selectionModel(), &QItemSelectionModel::currentChanged,
                this, [this, table](const QModelIndex&, const QModelIndex&) {
                    if (m_tabWidget->currentWidget() == table) {
                        updateFormulaBarForTable(table);
                    }
                });

        m_tabWidget->addTab(table, model->sheetData().name);
    }
    m_tabWidget->blockSignals(false);

    m_loaded = true;
    m_copyBtn->setEnabled(true);
    m_fitColsBtn->setEnabled(true);
    m_sheetCountLabel->setText(
        tr("%1 %2  •  Read-only").arg(workbook.sheets.size()).arg(workbook.sheets.size() == 1 ? tr("sheet") : tr("sheets"))
    );

    m_contentStack->setCurrentWidget(m_workbookPage);
    if (m_tabWidget->count() > 0) {
        m_tabWidget->setCurrentIndex(0);
        updateFormulaBarForTable(qobject_cast<QTableView*>(m_tabWidget->widget(0)));
    }
    updateStatusForCurrentSheet();
    emit fileLoaded(m_currentFilePath);
}

void SheetViewer::closeFile() {
    m_loadGeneration->fetch_add(1, std::memory_order_relaxed);
    m_currentFilePath.clear();
    m_lastError.clear();
    m_loaded = false;
    if (m_tabWidget) {
        m_tabWidget->blockSignals(true);
        while (m_tabWidget->count() > 0) {
            QWidget* w = m_tabWidget->widget(0);
            m_tabWidget->removeTab(0);
            delete w;
        }
        m_tabWidget->blockSignals(false);
    }
    if (m_cellRefLabel) m_cellRefLabel->setText(QStringLiteral("—"));
    if (m_formulaReadout) m_formulaReadout->clear();
    if (m_sheetCountLabel) m_sheetCountLabel->clear();
    if (m_copyBtn) m_copyBtn->setEnabled(false);
    if (m_fitColsBtn) m_fitColsBtn->setEnabled(false);
}

void SheetViewer::clearCache() {
    sheetCache().clear();
}

int SheetViewer::sheetCount() const {
    return m_tabWidget ? m_tabWidget->count() : 0;
}

QStringList SheetViewer::sheetNames() const {
    QStringList names;
    if (!m_tabWidget) return names;
    for (int i = 0; i < m_tabWidget->count(); ++i) {
        names.append(m_tabWidget->tabText(i));
    }
    return names;
}

int SheetViewer::currentSheetIndex() const {
    return m_tabWidget ? m_tabWidget->currentIndex() : -1;
}

void SheetViewer::setCurrentSheetIndex(int index) {
    if (m_tabWidget && index >= 0 && index < m_tabWidget->count()) {
        m_tabWidget->setCurrentIndex(index);
    }
}

SheetModel* SheetViewer::sheetModel(int index) const {
    if (!m_tabWidget || index < 0 || index >= m_tabWidget->count()) {
        return nullptr;
    }
    auto* table = qobject_cast<QTableView*>(m_tabWidget->widget(index));
    return table ? qobject_cast<SheetModel*>(table->model()) : nullptr;
}

bool SheetViewer::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        auto* ke = static_cast<QKeyEvent*>(event);
        if (ke->matches(QKeySequence::Copy) && qobject_cast<QTableView*>(watched)) {
            copySelectionToClipboard();
            return true;
        }
    }
    return IViewer::eventFilter(watched, event);
}

void SheetViewer::copySelectionToClipboard() {
    auto* table = qobject_cast<QTableView*>(m_tabWidget->currentWidget());
    if (!table || !table->selectionModel()) {
        return;
    }
    const QModelIndexList selected = table->selectionModel()->selectedIndexes();
    if (selected.isEmpty()) {
        return;
    }

    int minRow = selected.first().row();
    int maxRow = minRow;
    int minCol = selected.first().column();
    int maxCol = minCol;
    for (const QModelIndex& idx : selected) {
        minRow = std::min(minRow, idx.row());
        maxRow = std::max(maxRow, idx.row());
        minCol = std::min(minCol, idx.column());
        maxCol = std::max(maxCol, idx.column());
    }

    QStringList lines;
    lines.reserve(maxRow - minRow + 1);
    for (int r = minRow; r <= maxRow; ++r) {
        QStringList cols;
        cols.reserve(maxCol - minCol + 1);
        for (int c = minCol; c <= maxCol; ++c) {
            const QModelIndex idx = table->model()->index(r, c);
            cols.append(table->selectionModel()->isSelected(idx)
                            ? idx.data(Qt::DisplayRole).toString()
                            : QString());
        }
        lines.append(cols.join('\t'));
    }

    QApplication::clipboard()->setText(lines.join('\n'));
    emit statusMessageChanged(tr("Copied %1 %2 to clipboard")
                                  .arg(selected.size())
                                  .arg(selected.size() == 1 ? tr("cell") : tr("cells")));
}

void SheetViewer::autoFitCurrentColumns() {
    auto* table = qobject_cast<QTableView*>(m_tabWidget->currentWidget());
    if (!table) {
        return;
    }
    table->resizeColumnsToContents();
    for (int c = 0; c < table->model()->columnCount(); ++c) {
        table->setColumnWidth(c, std::clamp(table->columnWidth(c) + 12, 60, 480));
    }
}

void SheetViewer::onCurrentSheetChanged(int index) {
    auto* table = qobject_cast<QTableView*>(m_tabWidget->widget(index));
    updateFormulaBarForTable(table);
    updateStatusForCurrentSheet();
}

void SheetViewer::updateFormulaBarForTable(QTableView* table) {
    if (!table || !table->selectionModel()) {
        m_cellRefLabel->setText(QStringLiteral("—"));
        m_formulaReadout->clear();
        return;
    }
    const QModelIndex idx = table->currentIndex();
    auto* model = qobject_cast<SheetModel*>(table->model());
    if (!idx.isValid() || !model) {
        m_cellRefLabel->setText(QStringLiteral("—"));
        m_formulaReadout->clear();
        return;
    }

    m_cellRefLabel->setText(SheetModel::cellReference(idx.row(), idx.column()));
    if (const SheetCell* cell = model->cellAt(idx.row(), idx.column())) {
        if (!cell->formula.isEmpty()) {
            m_formulaReadout->setText(
                QStringLiteral("=%1   (%2)").arg(cell->formula, cell->displayText)
            );
        } else {
            m_formulaReadout->setText(cell->displayText);
        }
    } else {
        m_formulaReadout->clear();
    }
}

void SheetViewer::updateStatusForCurrentSheet() {
    const int idx = currentSheetIndex();
    SheetModel* model = sheetModel(idx);
    if (!model) {
        return;
    }
    const SheetData& s = model->sheetData();
    QString msg = tr("%1  •  %2  •  %3 rows × %4 columns")
                      .arg(QFileInfo(m_currentFilePath).fileName(), s.name)
                      .arg(s.rowCount)
                      .arg(s.colCount);
    if (s.truncated) {
        msg += tr(" (display truncated for safety)");
    }
    emit statusMessageChanged(msg);
}

void SheetViewer::showErrorState(const QString& title, const QString& message) {
    m_messageTitle->setText(title);
    m_messageBody->setText(message);
    m_contentStack->setCurrentWidget(m_messagePage);
}

} // namespace QuickView::Sheet
