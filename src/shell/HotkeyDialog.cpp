#include "shell/HotkeyDialog.h"

#include "shell/GlobalHotkey.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace QuickView::Shell {

HotkeyDialog::HotkeyDialog(const QKeySequence& currentShortcut, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Configure Preview Shortcut"));
    setModal(true);
    setMinimumWidth(400);

    auto* root = new QVBoxLayout(this);
    root->setSpacing(12);

    auto* info = new QLabel(
        tr("Press the shortcut to preview the selected file in File Explorer or on the Desktop.\n"
           "Press the same shortcut or Esc to close the preview."),
        this
    );
    info->setWordWrap(true);
    root->addWidget(info);

    auto* row = new QHBoxLayout();
    m_keyEdit = new QKeySequenceEdit(currentShortcut, this);
    m_keyEdit->setMaximumSequenceLength(1);
    row->addWidget(m_keyEdit, 1);

    auto* resetBtn = new QPushButton(tr("Reset Default"), this);
    resetBtn->setAutoDefault(false);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        m_keyEdit->setKeySequence(GlobalHotkey::defaultShortcut());
        m_errorLabel->clear();
    });
    row->addWidget(resetBtn);
    root->addLayout(row);

    m_errorLabel = new QLabel(this);
    m_errorLabel->setStyleSheet(QStringLiteral("color: #dc2626; font-size: 12px;"));
    m_errorLabel->setWordWrap(true);
    root->addWidget(m_errorLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        QString err;
        const auto spec = GlobalHotkey::toNativeSpec(m_keyEdit->keySequence(), &err);
        if (!spec.valid) {
            m_errorLabel->setText(err);
            return;
        }
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);
}

QKeySequence HotkeyDialog::selectedShortcut() const {
    return m_keyEdit->keySequence();
}

} // namespace QuickView::Shell
