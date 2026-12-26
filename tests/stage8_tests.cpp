#include "shell/ExplorerSelection.h"
#include "shell/GlobalHotkey.h"
#include "shell/SingleInstanceGuard.h"
#include "shell/TrayController.h"

#include <QKeySequence>
#include <QSignalSpy>
#include <QUuid>
#include <QtTest/QtTest>
#include <thread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

class Stage8Tests final : public QObject {
    Q_OBJECT

private slots:
    void singleInstanceForwardsUnicodeOpenAndActivate() {
        const QString serverName =
            QStringLiteral("QuickView_Test_%1").arg(QUuid::createUuid().toString(QUuid::Id128));

        QuickView::Shell::SingleInstanceGuard primary(serverName);
        QVERIFY(primary.tryStartPrimary());
        QVERIFY(primary.isPrimary());

        QSignalSpy openSpy(&primary, &QuickView::Shell::SingleInstanceGuard::openFileRequested);
        QSignalSpy activateSpy(&primary, &QuickView::Shell::SingleInstanceGuard::activateRequested);

        const QString unicodePath = QString::fromUtf8("D:/docs/प्रस्तुति_日本語_résumé.pdf");
        bool secondWasPrimary = true;
        {
            std::jthread t2([&]() {
                QuickView::Shell::SingleInstanceGuard second(serverName);
                secondWasPrimary = second.tryStartPrimary(unicodePath);
            });
            QVERIFY(QTest::qWaitFor([&]() { return openSpy.count() >= 1; }, 3000));
        }
        QVERIFY(!secondWasPrimary);
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(openSpy.first().at(0).toString(), unicodePath);

        bool thirdWasPrimary = true;
        {
            std::jthread t3([&]() {
                QuickView::Shell::SingleInstanceGuard third(serverName);
                thirdWasPrimary = third.tryStartPrimary();
            });
            QVERIFY(QTest::qWaitFor([&]() { return activateSpy.count() >= 1; }, 3000));
        }
        QVERIFY(!thirdWasPrimary);
        QCOMPARE(activateSpy.count(), 1);
    }

    void hotkeyConversionValidatesModifiersAndKeys() {
        QString err;
        const auto defSpec = QuickView::Shell::GlobalHotkey::toNativeSpec(
            QuickView::Shell::GlobalHotkey::defaultShortcut(), &err
        );
        QVERIFY2(defSpec.valid, qPrintable(err));
#ifdef Q_OS_WIN
        QCOMPARE(defSpec.virtualKey, static_cast<uint32_t>(VK_SPACE));
        QVERIFY(defSpec.modifiers & MOD_CONTROL);
        QVERIFY(!(defSpec.modifiers & MOD_SHIFT));
        QVERIFY(defSpec.modifiers & MOD_NOREPEAT);
#endif

        // Reject bare key with no modifier
        const auto badNoMod = QuickView::Shell::GlobalHotkey::toNativeSpec(QKeySequence(Qt::Key_Space), &err);
        QVERIFY(!badNoMod.valid);
        QVERIFY(!err.isEmpty());

        // Reject empty sequence
        const auto badEmpty = QuickView::Shell::GlobalHotkey::toNativeSpec(QKeySequence(), &err);
        QVERIFY(!badEmpty.valid);

        // Accept custom Alt+F10
        const auto custom = QuickView::Shell::GlobalHotkey::toNativeSpec(
            QKeySequence(Qt::ALT | Qt::Key_F10), &err
        );
        QVERIFY2(custom.valid, qPrintable(err));
#ifdef Q_OS_WIN
        QCOMPARE(custom.virtualKey, static_cast<uint32_t>(VK_F10));
        QVERIFY(custom.modifiers & MOD_ALT);
#endif
    }

    void explorerWindowAndTextInputClassification() {
        using QuickView::Shell::ExplorerSelection;
        using QuickView::Shell::ForegroundContext;

        QCOMPARE(ExplorerSelection::classifyWindowClass(QStringLiteral("CabinetWClass")),
                 ForegroundContext::Explorer);
        QCOMPARE(ExplorerSelection::classifyWindowClass(QStringLiteral("ExploreWClass")),
                 ForegroundContext::Explorer);
        QCOMPARE(ExplorerSelection::classifyWindowClass(QStringLiteral("Progman")),
                 ForegroundContext::Desktop);
        QCOMPARE(ExplorerSelection::classifyWindowClass(QStringLiteral("WorkerW")),
                 ForegroundContext::Desktop);
        QCOMPARE(ExplorerSelection::classifyWindowClass(QStringLiteral("Notepad")),
                 ForegroundContext::OtherApp);

        QVERIFY(ExplorerSelection::isTextInputWindowClass(QStringLiteral("Edit")));
        QVERIFY(ExplorerSelection::isTextInputWindowClass(QStringLiteral("RICHEDIT50W")));
        QVERIFY(ExplorerSelection::isTextInputWindowClass(QStringLiteral("ComboBox")));
        QVERIFY(ExplorerSelection::isTextInputWindowClass(QStringLiteral("SearchEditBoxWrapperClass")));
        QVERIFY(!ExplorerSelection::isTextInputWindowClass(QStringLiteral("DirectUIHWND")));
        QVERIFY(!ExplorerSelection::isTextInputWindowClass(QStringLiteral("SysListView32")));
    }

    void createsCrispAppIcon() {
        const QIcon icon = QuickView::Shell::TrayController::createAppIcon();
        QVERIFY(!icon.isNull());
        QVERIFY(!icon.pixmap(32, 32).isNull());
    }
};

QTEST_MAIN(Stage8Tests)
#include "stage8_tests.moc"
