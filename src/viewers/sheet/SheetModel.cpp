#include "viewers/sheet/SheetModel.h"

#include <QFont>

namespace QuickView::Sheet {

SheetModel::SheetModel(SheetData data, QObject* parent)
    : QAbstractTableModel(parent)
    , m_data(std::move(data)) {}

int SheetModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_data.rowCount;
}

int SheetModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : m_data.colCount;
}

const SheetCell* SheetModel::cellAt(int row0, int col0) const {
    if (row0 < 0 || col0 < 0 || row0 >= m_data.rowCount || col0 >= m_data.colCount) {
        return nullptr;
    }
    const auto it = m_data.cells.constFind(SheetData::makeKey(row0, col0));
    return it == m_data.cells.constEnd() ? nullptr : &it.value();
}

QVariant SheetModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }

    const SheetCell* cell = cellAt(index.row(), index.column());
    if (!cell) {
        return {};
    }

    switch (role) {
    case Qt::DisplayRole:
    case Qt::ToolTipRole:
        return cell->displayText;
    case Qt::TextAlignmentRole:
        return static_cast<int>((cell->isNumeric ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter);
    case Qt::FontRole:
        if (cell->isBold) {
            QFont f;
            f.setBold(true);
            return f;
        }
        return {};
    case Qt::BackgroundRole:
        if (cell->background.isValid() && cell->background.alpha() > 0) {
            return cell->background;
        }
        return {};
    case Qt::ForegroundRole:
        if (cell->foreground.isValid() && cell->foreground.alpha() > 0) {
            return cell->foreground;
        }
        return {};
    default:
        return {};
    }
}

QVariant SheetModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole && role != Qt::TextAlignmentRole) {
        return {};
    }
    if (role == Qt::TextAlignmentRole) {
        return static_cast<int>(Qt::AlignCenter);
    }
    if (orientation == Qt::Horizontal) {
        return excelColumnName(section);
    }
    return QString::number(section + 1);
}

Qt::ItemFlags SheetModel::flags(const QModelIndex& index) const {
    if (!index.isValid()) {
        return Qt::NoItemFlags;
    }
    // Strictly read-only
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

QString SheetModel::excelColumnName(int col0) {
    QString result;
    int n = col0;
    while (n >= 0) {
        result.prepend(QChar('A' + (n % 26)));
        n = (n / 26) - 1;
    }
    return result;
}

QString SheetModel::cellReference(int row0, int col0) {
    return excelColumnName(col0) + QString::number(row0 + 1);
}

} // namespace QuickView::Sheet
