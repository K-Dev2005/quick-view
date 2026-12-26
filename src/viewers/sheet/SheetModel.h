#pragma once

#include <QAbstractTableModel>
#include <QColor>
#include <QHash>
#include <QString>
#include <QVector>
#include <cstdint>

namespace QuickView::Sheet {

struct SheetCell {
    QString displayText;
    QString formula;
    QColor background;
    QColor foreground;
    bool isNumeric = false;
    bool isBold = false;
};

struct SheetData {
    QString name;
    int rowCount = 0;
    int colCount = 0;
    bool truncated = false;
    QHash<quint64, SheetCell> cells; // key = makeKey(row0, col0)

    [[nodiscard]] static constexpr quint64 makeKey(int row0, int col0) {
        return (static_cast<quint64>(static_cast<uint32_t>(row0)) << 32) |
               static_cast<quint64>(static_cast<uint32_t>(col0));
    }
};

struct WorkbookData {
    QString filePath;
    QVector<SheetData> sheets;
    QString errorMessage;
};

class SheetModel final : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit SheetModel(SheetData data, QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] int columnCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    [[nodiscard]] QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    [[nodiscard]] Qt::ItemFlags flags(const QModelIndex& index) const override;

    [[nodiscard]] const SheetData& sheetData() const { return m_data; }
    [[nodiscard]] const SheetCell* cellAt(int row0, int col0) const;
    [[nodiscard]] static QString excelColumnName(int col0);
    [[nodiscard]] static QString cellReference(int row0, int col0);

private:
    SheetData m_data;
};

} // namespace QuickView::Sheet
