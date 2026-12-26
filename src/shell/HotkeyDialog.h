#pragma once

#include <QDialog>
#include <QKeySequence>

class QKeySequenceEdit;
class QLabel;

namespace QuickView::Shell {

class HotkeyDialog final : public QDialog {
    Q_OBJECT

public:
    explicit HotkeyDialog(const QKeySequence& currentShortcut, QWidget* parent = nullptr);

    [[nodiscard]] QKeySequence selectedShortcut() const;

private:
    QKeySequenceEdit* m_keyEdit = nullptr;
    QLabel* m_errorLabel = nullptr;
};

} // namespace QuickView::Shell
