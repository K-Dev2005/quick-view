#include "app/AppInfo.h"
#include "app/MainWindow.h"
#include "shell/SingleInstanceGuard.h"
#include "shell/TrayController.h"
#include "viewers/office/OfficeDaemon.h"
#include "viewers/sheet/SheetViewer.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

int main(int argc, char* argv[]) {
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(
        Qt::HighDpiScaleFactorRoundingPolicy::PassThrough
    );

    QApplication app(argc, argv);
    app.setApplicationName(QString::fromLatin1(QuickView::AppInfo::kAppName));
    app.setApplicationDisplayName(QString::fromLatin1(QuickView::AppInfo::kAppDisplayName));
    app.setOrganizationName(QString::fromLatin1(QuickView::AppInfo::kOrganizationName));
    app.setApplicationVersion(QString::fromLatin1(QuickView::AppInfo::kAppVersion));
    app.setQuitOnLastWindowClosed(false);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QObject::tr("Fast, lightweight Windows file preview and light editing app.")
    );
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption trayOption(QStringLiteral("tray"),
                                  QObject::tr("Start quietly in the system tray."));
    parser.addOption(trayOption);
    parser.addPositionalArgument(QStringLiteral("file"),
                                 QObject::tr("File to open on startup."),
                                 QStringLiteral("[file]"));
    parser.process(app);

    const QStringList args = parser.positionalArguments();
    const QString initialFile = args.isEmpty()
                                    ? QString()
                                    : QFileInfo(QDir::fromNativeSeparators(args.first())).absoluteFilePath();
    const bool startInTray = parser.isSet(trayOption) && initialFile.isEmpty();

    QuickView::Shell::SingleInstanceGuard instanceGuard;
    if (!instanceGuard.tryStartPrimary(initialFile)) {
        return 0; // Forwarded command cleanly to the already-running instance.
    }

    QuickView::MainWindow window;
    QuickView::Shell::TrayController tray(&window);
    tray.initialize();

    const bool trayActive = tray.isTrayAvailable();
    window.setTrayModeEnabled(trayActive);
    app.setQuitOnLastWindowClosed(!trayActive);
    window.setHotkeySettingsHandler([&tray]() {
        tray.openShortcutDialog();
    });

    QObject::connect(&instanceGuard, &QuickView::Shell::SingleInstanceGuard::openFileRequested,
                     &window, [&window](const QString& path) {
                         window.setPreviewMode(false);
                         window.openFile(path);
                         window.showNormal();
                         window.raise();
                         window.activateWindow();
                     });
    QObject::connect(&instanceGuard, &QuickView::Shell::SingleInstanceGuard::activateRequested,
                     &window, [&window]() {
                         window.setPreviewMode(false);
                         window.showNormal();
                         window.raise();
                         window.activateWindow();
                     });

    if (!startInTray || !trayActive) {
        window.show();
    }

    if (!initialFile.isEmpty()) {
        QTimer::singleShot(0, &window, [&window, initialFile]() {
            window.openFile(initialFile);
        });
    }

    // Warm up LibreOffice daemon quietly after launch so the first Word/PowerPoint preview is fast.
    QTimer::singleShot(1200, &app, []() {
        QuickView::Office::OfficeDaemon::instance().warmup();
    });

    QObject::connect(&app, &QCoreApplication::aboutToQuit, &app, []() {
        QuickView::Office::OfficeDaemon::instance().shutdown();
        QuickView::Sheet::SheetViewer::clearCache();
    });

    return app.exec();
}
