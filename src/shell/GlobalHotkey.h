#pragma once

#include <QAbstractNativeEventFilter>
#include <QKeySequence>
#include <QObject>
#include <QString>
#include <cstdint>

namespace QuickView::Shell {

struct NativeHotkeySpec {
    bool valid = false;
    uint32_t modifiers = 0; // Win32 MOD_* flags
    uint32_t virtualKey = 0; // Win32 VK_* code
};

class GlobalHotkey final : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT

public:
    explicit GlobalHotkey(QObject* parent = nullptr);
    ~GlobalHotkey() override;

    bool registerShortcut(const QKeySequence& sequence, QString* errorOut = nullptr);
    void unregisterShortcut();

    [[nodiscard]] bool isRegistered() const { return m_registered; }
    [[nodiscard]] QKeySequence currentShortcut() const { return m_currentSequence; }
    [[nodiscard]] static QKeySequence defaultShortcut();

    [[nodiscard]] static NativeHotkeySpec toNativeSpec(const QKeySequence& sequence, QString* errorOut = nullptr);

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

signals:
    void activated();

private:
    static constexpr int kHotkeyId = 0x5156; // 'QV'
    QKeySequence m_currentSequence;
    bool m_registered = false;
    bool m_filterInstalled = false;
};

} // namespace QuickView::Shell
