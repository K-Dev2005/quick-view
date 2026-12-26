#pragma once

#include <QString>
#include <cstdint>

namespace QuickView::Shell {

enum class ForegroundContext {
    OtherApp,
    Explorer,
    Desktop
};

struct SelectionQueryResult {
    ForegroundContext context = ForegroundContext::OtherApp;
    bool isTypingOrRenaming = false;
    QString selectedFilePath;
    QString statusNote;
};

class ExplorerSelection {
public:
    // Ultra-cheap check (no COM calls) returning true only if Explorer or Desktop is foreground.
    [[nodiscard]] static bool isExplorerOrDesktopForeground();

    // Inspects the current foreground window (File Explorer windows/tabs or Desktop).
    // Returns isTypingOrRenaming=true if the user is renaming a file or typing in a text box.
    [[nodiscard]] static SelectionQueryResult queryForegroundSelection();

    // Pure classification helpers (unit-testable without live Explorer windows).
    [[nodiscard]] static ForegroundContext classifyWindowClass(const QString& className);
    [[nodiscard]] static bool isTextInputWindowClass(const QString& className);

    // Windows startup registry toggle (HKCU\...\Run\QuickGlance).
    [[nodiscard]] static bool isAutoStartEnabled();
    static bool setAutoStartEnabled(bool enabled, QString* errorOut = nullptr);
};

} // namespace QuickView::Shell
