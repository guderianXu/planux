#pragma once

#include <QByteArray>
#include <QDeadlineTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QThread>
#include <functional>
#include <memory>

// Owned by the native QPA. Only the GUI thread can change lock or lease state.
// The PAM worker receives a single detached buffer, never a display handle.
class PlanuxNativeLock final : public QObject {
public:
    struct Display {
        std::function<void(bool)> isolate;
        std::function<bool(int, const QString &, bool)> paint;
        std::function<void()> fail;
        std::function<void()> wake = {};
    };
    explicit PlanuxNativeLock(Display display);
    ~PlanuxNativeLock() override;
    bool locked() const { return m_locked; }
    bool filterKey(int key, Qt::KeyboardModifiers modifiers, bool down, const char *text);
    void seatLost();
    void seatRestored();
    void changingDisplays() {
        m_active = m_confirmed = false;
        discardInput();
    }

    using Attach = std::function<bool(std::function<void(bool)>)>;
    Attach attach = [this](auto access) {
        if (m_access || !access || !listen()) return false;
        m_access = std::move(access);
        return true;
    };

private:
    friend class NativeLockTest;
    bool listen();
    bool request(int lease);
    void acceptClient();
    void releaseLease();
    void discardInput();
    void submit();
    bool paint(bool verify);
    bool available() const;

    Display m_display;
    std::function<void(bool)> m_access;
    QByteArray m_account;
    QByteArray m_secret;
    QString m_message;
    int m_listener = -1;
    int m_lease = -1;
    std::unique_ptr<QSocketNotifier> m_watch;
    QThread *m_worker = nullptr;
    QDeadlineTimer m_retry;
    quint64 m_epoch = 0;
    bool m_locked = false;
    bool m_active = true;
    bool m_confirmed = false;
};
