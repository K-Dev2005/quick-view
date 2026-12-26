#include "shell/ExplorerSelection.h"

#include "app/AppInfo.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <exdisp.h>
#include <objbase.h>
#include <shldisp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <uiautomation.h>
#include <wrl/client.h>
#endif

namespace QuickView::Shell {

ForegroundContext ExplorerSelection::classifyWindowClass(const QString& className) {
    if (className == QLatin1String("CabinetWClass") || className == QLatin1String("ExploreWClass")) {
        return ForegroundContext::Explorer;
    }
    if (className == QLatin1String("Progman") || className == QLatin1String("WorkerW")) {
        return ForegroundContext::Desktop;
    }
    return ForegroundContext::OtherApp;
}

bool ExplorerSelection::isTextInputWindowClass(const QString& className) {
    const QString lower = className.toLower();
    return lower == QLatin1String("edit") ||
           lower == QLatin1String("combobox") ||
           lower == QLatin1String("textbox") ||
           lower == QLatin1String("searcheditboxwrapperclass") ||
           lower.startsWith(QLatin1String("richedit"));
}

#ifdef Q_OS_WIN
namespace {

using Microsoft::WRL::ComPtr;

class ComApartmentScope {
public:
    ComApartmentScope() {
        const HRESULT hr = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        m_shouldUninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ComApartmentScope() {
        if (m_shouldUninit) {
            ::CoUninitialize();
        }
    }
    ComApartmentScope(const ComApartmentScope&) = delete;
    ComApartmentScope& operator=(const ComApartmentScope&) = delete;

private:
    bool m_shouldUninit = false;
};

QString getWindowClassString(HWND hwnd) {
    if (!hwnd) {
        return {};
    }
    wchar_t buf[256] = {};
    const int len = ::GetClassNameW(hwnd, buf, static_cast<int>(sizeof(buf) / sizeof(buf[0])));
    return len > 0 ? QString::fromWCharArray(buf, len) : QString();
}

HWND findActiveExplorerTabHwnd(HWND explorerHwnd) {
    HWND fallback = nullptr;
    HWND child = ::FindWindowExW(explorerHwnd, nullptr, L"ShellTabWindowClass", nullptr);
    while (child) {
        if (::IsWindowVisible(child)) {
            return child;
        }
        if (!fallback) {
            fallback = child;
        }
        child = ::FindWindowExW(explorerHwnd, child, L"ShellTabWindowClass", nullptr);
    }
    return fallback;
}

bool isFocusedControlTextInput(HWND fgHwnd) {
    // 1. Fast Win32 focus-class check (catches inline file rename Edit boxes, address bar, etc.)
    DWORD pid = 0;
    const DWORD threadId = ::GetWindowThreadProcessId(fgHwnd, &pid);
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    if (threadId != 0 && ::GetGUIThreadInfo(threadId, &gti) && gti.hwndFocus) {
        if (ExplorerSelection::isTextInputWindowClass(getWindowClassString(gti.hwndFocus))) {
            return true;
        }
    }

    // 2. UI Automation check (catches Windows 11 XAML/WinUI3 search boxes, address bar, and rename edits)
    ComPtr<IUIAutomation> uia;
    if (FAILED(::CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia))) || !uia) {
        return false;
    }

    ComPtr<IUIAutomationElement> focused;
    if (FAILED(uia->GetFocusedElement(&focused)) || !focused) {
        return false;
    }

    CONTROLTYPEID controlType = 0;
    if (SUCCEEDED(focused->get_CurrentControlType(&controlType))) {
        if (controlType == UIA_EditControlTypeId ||
            controlType == UIA_DocumentControlTypeId ||
            controlType == UIA_ComboBoxControlTypeId) {
            return true;
        }
    }

    return false;
}

QString extractSelectedPathFromBrowser(IShellBrowser* browser) {
    if (!browser) {
        return {};
    }

    ComPtr<IShellView> shellView;
    if (FAILED(browser->QueryActiveShellView(&shellView)) || !shellView) {
        return {};
    }

    ComPtr<IShellItemArray> items;
    if (FAILED(shellView->GetItemObject(SVGIO_SELECTION, IID_PPV_ARGS(&items))) || !items) {
        return {};
    }

    DWORD count = 0;
    if (FAILED(items->GetCount(&count)) || count == 0) {
        return {};
    }

    ComPtr<IShellItem> item;
    if (FAILED(items->GetItemAt(0, &item)) || !item) {
        return {};
    }

    PWSTR rawPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) || !rawPath) {
        return {};
    }

    const QString path = QString::fromWCharArray(rawPath);
    ::CoTaskMemFree(rawPath);
    return path;
}

QString querySelectedFromExplorerWindow(HWND fgHwnd, IShellWindows* shellWindows) {
    const HWND activeTabHwnd = findActiveExplorerTabHwnd(fgHwnd);

    long count = 0;
    if (FAILED(shellWindows->get_Count(&count))) {
        return {};
    }

    ComPtr<IShellBrowser> fallbackBrowser;

    for (long i = 0; i < count; ++i) {
        VARIANT idx;
        ::VariantInit(&idx);
        idx.vt = VT_I4;
        idx.lVal = i;

        ComPtr<IDispatch> disp;
        if (FAILED(shellWindows->Item(idx, &disp)) || !disp) {
            continue;
        }

        ComPtr<IWebBrowserApp> webBrowser;
        if (FAILED(disp.As(&webBrowser)) || !webBrowser) {
            continue;
        }

        SHANDLE_PTR hwndVal = 0;
        if (FAILED(webBrowser->get_HWND(&hwndVal)) || reinterpret_cast<HWND>(hwndVal) != fgHwnd) {
            continue;
        }

        ComPtr<IServiceProvider> serviceProvider;
        if (FAILED(webBrowser.As(&serviceProvider)) || !serviceProvider) {
            continue;
        }

        ComPtr<IShellBrowser> shellBrowser;
        if (FAILED(serviceProvider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&shellBrowser))) || !shellBrowser) {
            continue;
        }

        if (activeTabHwnd) {
            HWND tabHwnd = nullptr;
            if (SUCCEEDED(shellBrowser->GetWindow(&tabHwnd)) && tabHwnd == activeTabHwnd) {
                return extractSelectedPathFromBrowser(shellBrowser.Get());
            }
        }

        if (!fallbackBrowser) {
            fallbackBrowser = shellBrowser;
        }
    }

    return extractSelectedPathFromBrowser(fallbackBrowser.Get());
}

QString querySelectedFromDesktop(IShellWindows* shellWindows) {
    VARIANT vtEmpty;
    ::VariantInit(&vtEmpty);
    long desktopHwnd = 0;
    ComPtr<IDispatch> disp;
    if (FAILED(shellWindows->FindWindowSW(&vtEmpty, &vtEmpty, SWC_DESKTOP, &desktopHwnd,
                                          SWFO_NEEDDISPATCH, &disp)) || !disp) {
        return {};
    }

    ComPtr<IServiceProvider> serviceProvider;
    if (FAILED(disp.As(&serviceProvider)) || !serviceProvider) {
        return {};
    }

    ComPtr<IShellBrowser> shellBrowser;
    if (FAILED(serviceProvider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&shellBrowser))) || !shellBrowser) {
        return {};
    }

    return extractSelectedPathFromBrowser(shellBrowser.Get());
}

} // namespace
#endif

bool ExplorerSelection::isExplorerOrDesktopForeground() {
#ifdef Q_OS_WIN
    const HWND fg = ::GetForegroundWindow();
    if (!fg) {
        return false;
    }
    return classifyWindowClass(getWindowClassString(fg)) != ForegroundContext::OtherApp;
#else
    return false;
#endif
}

SelectionQueryResult ExplorerSelection::queryForegroundSelection() {
    SelectionQueryResult result;

#ifdef Q_OS_WIN
    const HWND fg = ::GetForegroundWindow();
    if (!fg) {
        return result;
    }

    const QString className = getWindowClassString(fg);
    result.context = classifyWindowClass(className);
    if (result.context == ForegroundContext::OtherApp) {
        return result;
    }

    ComApartmentScope com;

    if (isFocusedControlTextInput(fg)) {
        result.isTypingOrRenaming = true;
        result.statusNote = QObject::tr("Ignored preview shortcut while typing or renaming.");
        return result;
    }

    ComPtr<IShellWindows> shellWindows;
    if (FAILED(::CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shellWindows))) || !shellWindows) {
        result.statusNote = QObject::tr("Could not connect to Windows Shell.");
        return result;
    }

    if (result.context == ForegroundContext::Explorer) {
        result.selectedFilePath = querySelectedFromExplorerWindow(fg, shellWindows.Get());
    } else if (result.context == ForegroundContext::Desktop) {
        result.selectedFilePath = querySelectedFromDesktop(shellWindows.Get());
    }

    if (result.selectedFilePath.isEmpty()) {
        result.statusNote = QObject::tr("No file selected in Explorer or on the Desktop.");
    }
#endif

    return result;
}

bool ExplorerSelection::isAutoStartEnabled() {
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    return reg.contains(QString::fromLatin1(AppInfo::kAppName));
#else
    return false;
#endif
}

bool ExplorerSelection::setAutoStartEnabled(bool enabled, QString* errorOut) {
#ifdef Q_OS_WIN
    QSettings reg(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    const QString key = QString::fromLatin1(AppInfo::kAppName);
    if (enabled) {
        const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
        reg.setValue(key, QStringLiteral("\"%1\" --tray").arg(exe));
    } else {
        reg.remove(key);
    }
    reg.sync();
    if (reg.status() != QSettings::NoError) {
        if (errorOut) {
            *errorOut = QObject::tr("Could not update Windows startup setting.");
        }
        return false;
    }
    return true;
#else
    Q_UNUSED(enabled);
    if (errorOut) {
        *errorOut = QObject::tr("Startup registration is only supported on Windows.");
    }
    return false;
#endif
}

} // namespace QuickView::Shell
