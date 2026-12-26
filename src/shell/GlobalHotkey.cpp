#include "shell/GlobalHotkey.h"

#include <QCoreApplication>
#include <QKeyCombination>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace QuickView::Shell {

namespace {

uint32_t qtKeyToWinVk(int key) {
#ifdef Q_OS_WIN
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return static_cast<uint32_t>('A' + (key - Qt::Key_A));
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        return static_cast<uint32_t>('0' + (key - Qt::Key_0));
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        return static_cast<uint32_t>(VK_F1 + (key - Qt::Key_F1));
    }

    switch (key) {
    case Qt::Key_Space:     return VK_SPACE;
    case Qt::Key_Return:
    case Qt::Key_Enter:     return VK_RETURN;
    case Qt::Key_Escape:    return VK_ESCAPE;
    case Qt::Key_Tab:       return VK_TAB;
    case Qt::Key_Backspace: return VK_BACK;
    case Qt::Key_Insert:    return VK_INSERT;
    case Qt::Key_Delete:    return VK_DELETE;
    case Qt::Key_Home:      return VK_HOME;
    case Qt::Key_End:       return VK_END;
    case Qt::Key_PageUp:    return VK_PRIOR;
    case Qt::Key_PageDown:  return VK_NEXT;
    case Qt::Key_Left:      return VK_LEFT;
    case Qt::Key_Right:     return VK_RIGHT;
    case Qt::Key_Up:        return VK_UP;
    case Qt::Key_Down:      return VK_DOWN;
    case Qt::Key_QuoteLeft: return VK_OEM_3;
    case Qt::Key_Minus:     return VK_OEM_MINUS;
    case Qt::Key_Equal:     return VK_OEM_PLUS;
    case Qt::Key_BracketLeft:  return VK_OEM_4;
    case Qt::Key_BracketRight: return VK_OEM_6;
    case Qt::Key_Backslash:    return VK_OEM_5;
    case Qt::Key_Semicolon:    return VK_OEM_1;
    case Qt::Key_Apostrophe:   return VK_OEM_7;
    case Qt::Key_Comma:        return VK_OEM_COMMA;
    case Qt::Key_Period:       return VK_OEM_PERIOD;
    case Qt::Key_Slash:        return VK_OEM_2;
    default:
        return 0;
    }
#else
    Q_UNUSED(key);
    return 0;
#endif
}

} // namespace

GlobalHotkey::GlobalHotkey(QObject* parent)
    : QObject(parent) {
    if (QCoreApplication* app = QCoreApplication::instance()) {
        app->installNativeEventFilter(this);
        m_filterInstalled = true;
    }
}

GlobalHotkey::~GlobalHotkey() {
    unregisterShortcut();
    if (m_filterInstalled) {
        if (QCoreApplication* app = QCoreApplication::instance()) {
            app->removeNativeEventFilter(this);
        }
        m_filterInstalled = false;
    }
}

QKeySequence GlobalHotkey::defaultShortcut() {
    return QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Space);
}

NativeHotkeySpec GlobalHotkey::toNativeSpec(const QKeySequence& sequence, QString* errorOut) {
    NativeHotkeySpec spec;
    if (sequence.isEmpty() || sequence.count() != 1) {
        if (errorOut) {
            *errorOut = QObject::tr("Please choose a single key combination (for example, Ctrl+Shift+Space).");
        }
        return spec;
    }

    const QKeyCombination combo = sequence[0];
    const Qt::KeyboardModifiers mods = combo.keyboardModifiers();
    const Qt::Key key = combo.key();

#ifdef Q_OS_WIN
    uint32_t winMods = 0;
    if (mods.testFlag(Qt::ControlModifier)) winMods |= MOD_CONTROL;
    if (mods.testFlag(Qt::ShiftModifier))   winMods |= MOD_SHIFT;
    if (mods.testFlag(Qt::AltModifier))     winMods |= MOD_ALT;
    if (mods.testFlag(Qt::MetaModifier))    winMods |= MOD_WIN;

    if (winMods == 0) {
        if (errorOut) {
            *errorOut = QObject::tr("Include at least one modifier key (Ctrl, Shift, Alt, or Win).");
        }
        return spec;
    }

    const uint32_t vk = qtKeyToWinVk(static_cast<int>(key));
    if (vk == 0) {
        if (errorOut) {
            *errorOut = QObject::tr("That key cannot be used as a global Windows shortcut.");
        }
        return spec;
    }

    spec.valid = true;
    spec.modifiers = winMods | MOD_NOREPEAT;
    spec.virtualKey = vk;
#else
    Q_UNUSED(mods);
    Q_UNUSED(key);
    if (errorOut) {
        *errorOut = QObject::tr("Global shortcuts are only supported on Windows.");
    }
#endif
    return spec;
}

bool GlobalHotkey::registerShortcut(const QKeySequence& sequence, QString* errorOut) {
    const NativeHotkeySpec spec = toNativeSpec(sequence, errorOut);
    if (!spec.valid) {
        return false;
    }

#ifdef Q_OS_WIN
    // Try registering on the thread queue (hwnd = nullptr) so it works even while the main window is hidden.
    // Preserve previous registration if the new one fails.
    const bool hadOld = m_registered;
    const QKeySequence oldSeq = m_currentSequence;
    if (hadOld) {
        ::UnregisterHotKey(nullptr, kHotkeyId);
        m_registered = false;
    }

    if (!::RegisterHotKey(nullptr, kHotkeyId, spec.modifiers, spec.virtualKey)) {
        const DWORD err = ::GetLastError();
        if (errorOut) {
            if (err == ERROR_HOTKEY_ALREADY_REGISTERED) {
                *errorOut = tr("The shortcut %1 is already in use by another application.")
                                .arg(sequence.toString(QKeySequence::NativeText));
            } else {
                *errorOut = tr("Could not register shortcut %1 (Windows error %2).")
                                .arg(sequence.toString(QKeySequence::NativeText))
                                .arg(err);
            }
        }
        if (hadOld) {
            const NativeHotkeySpec oldSpec = toNativeSpec(oldSeq);
            if (oldSpec.valid && ::RegisterHotKey(nullptr, kHotkeyId, oldSpec.modifiers, oldSpec.virtualKey)) {
                m_registered = true;
                m_currentSequence = oldSeq;
            }
        }
        return false;
    }

    m_currentSequence = sequence;
    m_registered = true;
    return true;
#else
    Q_UNUSED(sequence);
    return false;
#endif
}

void GlobalHotkey::unregisterShortcut() {
#ifdef Q_OS_WIN
    if (m_registered) {
        ::UnregisterHotKey(nullptr, kHotkeyId);
        m_registered = false;
    }
#endif
}

bool GlobalHotkey::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) {
    Q_UNUSED(result);
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        auto* msg = static_cast<MSG*>(message);
        if (msg && msg->message == WM_HOTKEY && static_cast<int>(msg->wParam) == kHotkeyId) {
            emit activated();
            return true;
        }
    }
#else
    Q_UNUSED(eventType);
    Q_UNUSED(message);
#endif
    return false;
}

} // namespace QuickView::Shell
