#include "app/AppInfo.h"
#include "app/MainWindow.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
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

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QObject::tr("Fast, lightweight Windows file preview and light editing app.")
    );
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(QStringLiteral("file"),
                                 QObject::tr("File to open on startup."),
                                 QStringLiteral("[file]"));
    parser.process(app);

    QuickView::MainWindow window;
    window.show();

    const QStringList args = parser.positionalArguments();
    if (!args.isEmpty()) {
        const QString initialFile = QDir::fromNativeSeparators(args.first());
        QTimer::singleShot(0, &window, [&window, initialFile]() {
            window.openFile(initialFile);
        });
    }

    return app.exec();
}
