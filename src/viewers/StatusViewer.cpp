#include "viewers/StatusViewer.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProcess>
#include <QPushButton>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

namespace QuickView {

StatusViewer::StatusViewer(
    QString id,
    QString name,
    QStringList extensions,
    Mode mode,
    QString detailMessage,
    QWidget* parent
)
    : IViewer(parent)
    , m_id(std::move(id))
    , m_displayName(std::move(name))
    , m_extensions(std::move(extensions))
    , m_mode(mode)
    , m_detailMessage(std::move(detailMessage)) {

    auto* outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(32, 32, 32, 32);
    outerLayout->addStretch(1);

    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("statusCard"));
    card->setMaximumWidth(560);
    card->setFrameShape(QFrame::StyledPanel);

    auto* cardLayout = new QVBoxLayout(card);
    cardLayout->setContentsMargins(28, 28, 28, 28);
    cardLayout->setSpacing(12);

    m_badgeLabel = new QLabel(card);
    m_badgeLabel->setObjectName(QStringLiteral("statusBadge"));
    m_badgeLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    cardLayout->addWidget(m_badgeLabel, 0, Qt::AlignLeft);

    m_titleLabel = new QLabel(card);
    m_titleLabel->setObjectName(QStringLiteral("statusTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLayout->addWidget(m_titleLabel);

    m_messageLabel = new QLabel(card);
    m_messageLabel->setObjectName(QStringLiteral("statusMessage"));
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLayout->addWidget(m_messageLabel);

    m_metaLabel = new QLabel(card);
    m_metaLabel->setObjectName(QStringLiteral("statusMeta"));
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    cardLayout->addWidget(m_metaLabel);

    auto* buttonRow = new QHBoxLayout();
    buttonRow->setContentsMargins(0, 8, 0, 0);
    m_revealButton = new QPushButton(tr("Show in File Explorer"), card);
    m_revealButton->setVisible(false);
    connect(m_revealButton, &QPushButton::clicked, this, [this]() {
        if (m_currentFilePath.isEmpty()) {
            return;
        }
#ifdef Q_OS_WIN
        const QString nativePath = QFileInfo(m_currentFilePath).absoluteFilePath().replace('/', '\\');
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,\"%1\"").arg(nativePath)});
#else
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_currentFilePath).absolutePath()));
#endif
    });
    buttonRow->addWidget(m_revealButton);
    buttonRow->addStretch(1);
    cardLayout->addLayout(buttonRow);

    auto* centerRow = new QHBoxLayout();
    centerRow->addStretch(1);
    centerRow->addWidget(card, 1);
    centerRow->addStretch(1);

    outerLayout->addLayout(centerRow);
    outerLayout->addStretch(1);
}

QString StatusViewer::formatFileSize(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

LoadResult StatusViewer::openFile(const QString& filePath) {
    m_currentFilePath = filePath;

    const QFileInfo info(filePath);
    if (!info.exists()) {
        const QString msg = tr("The file could not be found. It may have been moved or deleted.");
        showMessage(tr("File Not Found"), msg, filePath);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    if (info.isDir()) {
        const QString msg = tr("QuickGlance opens files, not folders. Choose a supported file to preview.");
        showMessage(tr("Cannot Open Folder"), msg, filePath);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }

    QFile probe(filePath);
    if (!probe.open(QIODevice::ReadOnly)) {
        const QString msg = tr("Unable to read this file: %1").arg(probe.errorString());
        showMessage(tr("Cannot Read File"), msg, filePath);
        emit loadFailed(filePath, msg);
        return LoadResult::failure(msg);
    }
    probe.close();

    QString badgeText;
    QString titleText = info.fileName();
    QString bodyText = m_detailMessage;

    switch (m_mode) {
    case Mode::Planned:
        badgeText = tr("%1  •  COMING IN NEXT STAGE").arg(m_displayName.toUpper());
        if (bodyText.isEmpty()) {
            bodyText = tr("This file was recognized as %1, opened safely without modifying it. "
                          "Full rendering will be enabled in its upcoming stage.")
                           .arg(m_displayName);
        }
        break;
    case Mode::Unsupported:
        badgeText = tr("UNSUPPORTED FORMAT");
        if (bodyText.isEmpty()) {
            const QString ext = info.suffix().isEmpty()
                                    ? tr("(no extension)")
                                    : QStringLiteral(".%1").arg(info.suffix().toLower());
            bodyText = tr("QuickGlance does not have a viewer for %1 files yet.").arg(ext);
        }
        break;
    case Mode::Error:
        badgeText = tr("CANNOT OPEN FILE");
        titleText = info.fileName();
        break;
    }

    m_badgeLabel->setText(badgeText);
    m_badgeLabel->setProperty("severity", m_mode == Mode::Error ? "error" : (m_mode == Mode::Unsupported ? "warn" : "info"));
    m_badgeLabel->style()->unpolish(m_badgeLabel);
    m_badgeLabel->style()->polish(m_badgeLabel);

    m_titleLabel->setText(titleText);
    m_messageLabel->setText(bodyText);

    const QString extLabel = info.suffix().isEmpty() ? tr("None") : info.suffix().toUpper();
    const QString modifiedText = info.lastModified().toString(QLocale().dateTimeFormat(QLocale::ShortFormat));
    m_metaLabel->setText(tr("Type: %1\nSize: %2\nModified: %3\nLocation: %4")
                             .arg(extLabel, formatFileSize(info.size()), modifiedText, info.absolutePath()));

    m_revealButton->setVisible(info.exists());
    emit fileLoaded(filePath);
    emit statusMessageChanged(tr("%1 — %2").arg(info.fileName(), formatFileSize(info.size())));
    return LoadResult::success();
}

void StatusViewer::closeFile() {
    m_currentFilePath.clear();
    m_badgeLabel->clear();
    m_titleLabel->clear();
    m_messageLabel->clear();
    m_metaLabel->clear();
    m_revealButton->setVisible(false);
}

void StatusViewer::showMessage(const QString& title, const QString& message, const QString& filePath) {
    m_currentFilePath = filePath;
    m_badgeLabel->setText(tr("CANNOT OPEN FILE"));
    m_badgeLabel->setProperty("severity", "error");
    m_badgeLabel->style()->unpolish(m_badgeLabel);
    m_badgeLabel->style()->polish(m_badgeLabel);

    m_titleLabel->setText(title);
    m_messageLabel->setText(message);

    if (!filePath.isEmpty()) {
        m_metaLabel->setText(tr("Path: %1").arg(filePath));
        m_revealButton->setVisible(QFileInfo::exists(filePath));
    } else {
        m_metaLabel->clear();
        m_revealButton->setVisible(false);
    }
}

} // namespace QuickView
