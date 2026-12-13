#include "greeter-policy.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include "planux_typography.h"
#include <QQmlContext>
#include <QQuickView>
#include <QSocketNotifier>

#include <sys/socket.h>

class Login final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool setup READ setup CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    explicit Login(bool setup)
        : m_setup(setup), m_notifier(GREETER_AUTH_FD, QSocketNotifier::Read, this)
    {
        connect(&m_notifier, &QSocketNotifier::activated, this, [this] {
            char result = 0;
            if (recv(GREETER_AUTH_FD, &result, sizeof(result), MSG_TRUNC) != sizeof(result)) {
                m_notifier.setEnabled(false);
                QCoreApplication::exit(1);
                return;
            }
            if (result == 1) {
                QCoreApplication::quit();
                return;
            }
            m_busy = false;
            setError(m_setup ? QStringLiteral("无法设置密码，请重试。")
                             : QStringLiteral("密码不正确，请重试。"));
        });
    }

    bool setup() const { return m_setup; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }

    // Returns true once the authenticated broker owns this attempt.
    Q_INVOKABLE bool submit(const QString &password, const QString &confirmation)
    {
        if (m_busy)
            return false;
        if (m_setup && password != confirmation) {
            setError(QStringLiteral("两次输入的密码不一致。"));
            return false;
        }

        QByteArray secret = password.toUtf8();
        const bool valid = greeter_secret_valid(secret.constData(), size_t(secret.size()),
                                                 m_setup ? GREETER_SETUP : GREETER_LOGIN);
        if (!valid) {
            explicit_bzero(secret.data(), size_t(secret.size()));
            setError(m_setup ? QStringLiteral("密码至少需要 8 个字符，且长度不能超过 255 字节。")
                             : QStringLiteral("请输入密码。"));
            return false;
        }

        const qint64 written = send(GREETER_AUTH_FD, secret.constData(), size_t(secret.size()),
                                    MSG_NOSIGNAL);
        explicit_bzero(secret.data(), size_t(secret.size()));
        if (written != secret.size()) {
            QCoreApplication::exit(1);
            return false;
        }
        m_busy = true;
        setError(QString());
        return true;
    }

signals:
    void stateChanged();

private:
    void setError(const QString &error)
    {
        m_error = error;
        emit stateChanged();
    }

    bool m_setup;
    bool m_busy = false;
    QString m_error;
    QSocketNotifier m_notifier;
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    PlanuxFrame::configureTypography();
    if (app.platformName() != QStringLiteral("wayland"))
        return 1;
    QGuiApplication::setApplicationName(QStringLiteral("Planux Login"));
    Login login(app.arguments().contains(QStringLiteral("--setup")));
    QQuickView view;
    view.setFlags(Qt::Window | Qt::FramelessWindowHint);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.rootContext()->setContextProperty(QStringLiteral("login"), &login);
    view.setSource(QUrl(QStringLiteral("qrc:/greeter/Greeter.qml")));
    if (view.status() == QQuickView::Error)
        return 1;
    view.showFullScreen();
    return app.exec();
}

#include "main.moc"
