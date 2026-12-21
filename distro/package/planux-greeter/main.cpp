#include "greeter-policy.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickPaintedItem>
#include <memory>
#include "planux_typography.h"
#include <QQmlContext>
#include <QQuickView>
#include <QSocketNotifier>

#include <sys/socket.h>

// This private, fullscreen Wayland session runs before the desktop. Composite
// the pointer with the UI so it needs neither a cursor theme nor a DRM plane.
class GreeterPointer final : public QQuickPaintedItem
{
public:
    explicit GreeterPointer(QQuickView &view) : QQuickPaintedItem(view.contentItem())
    {
        setSize({28, 34});
        setZ(10000);
        setAcceptedMouseButtons(Qt::NoButton);
        setAcceptTouchEvents(false);
        setEnabled(false);
        setPosition(QPointF(view.width() / 2, view.height() / 2) - hotspot);
        QGuiApplication::setOverrideCursor(Qt::BlankCursor);
        view.installEventFilter(this);
    }

    ~GreeterPointer() override { QGuiApplication::restoreOverrideCursor(); }

    void paint(QPainter *painter) override
    {
        const QPolygonF arrow{{3, 3}, {3, 26}, {9, 20}, {14, 31},
                              {19, 29}, {14, 18}, {24, 18}};
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(QColor(18, 26, 39));
        painter->drawPolygon(arrow);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        switch (event->type()) {
        case QEvent::Enter:
            setPosition(static_cast<QEnterEvent *>(event)->position() - hotspot);
            setVisible(true);
            break;
        case QEvent::MouseMove:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick: {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->source() != Qt::MouseEventSynthesizedByQt) {
                setPosition(mouse->position() - hotspot);
                setVisible(true);
            }
            break;
        }
        case QEvent::Leave:
        case QEvent::TouchBegin:
            setVisible(false);
            break;
        default:
            break;
        }
        return false;
    }

private:
    const QPointF hotspot{3, 3};
};

class Installer final : public QObject
{
    Q_OBJECT
public:
    Installer() : m_notifier(GREETER_AUTH_FD, QSocketNotifier::Read, this)
    {
        connect(&m_notifier, &QSocketNotifier::activated, this, [this] {
            char data[65536];
            const auto size = recv(GREETER_AUTH_FD, data, sizeof(data), MSG_TRUNC);
            if (size <= 0 || size > qsizetype(sizeof(data))) {
                m_notifier.setEnabled(false);
                QCoreApplication::exit(1);
                return;
            }
            const auto packet = QJsonDocument::fromJson(QByteArray::fromRawData(data, size));
            if (!packet.isObject()) {
                QCoreApplication::exit(1);
                return;
            }
            emit response(packet.object().toVariantMap());
        });
    }

    Q_INVOKABLE void post(const QVariantMap &request)
    {
        const auto data = QJsonDocument(QJsonObject::fromVariantMap(request)).toJson(QJsonDocument::Compact);
        if (send(GREETER_AUTH_FD, data.constData(), size_t(data.size()), MSG_NOSIGNAL) != data.size())
            QCoreApplication::exit(1);
    }

signals:
    void response(const QVariantMap &message);

private:
    QSocketNotifier m_notifier;
};

class Login final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool setup READ setup CONSTANT)
    Q_PROPERTY(QString account READ account CONSTANT)
    Q_PROPERTY(bool nameError READ nameError NOTIFY stateChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)

public:
    Login(bool setup, const QString &account)
        : m_setup(setup), m_account(account), m_notifier(GREETER_AUTH_FD, QSocketNotifier::Read, this)
    {
        connect(&m_notifier, &QSocketNotifier::activated, this, [this] {
            char result = 0;
            if (recv(GREETER_AUTH_FD, &result, sizeof(result), MSG_TRUNC) != sizeof(result)) {
                m_notifier.setEnabled(false);
                QCoreApplication::exit(1);
                return;
            }
            if (result == GREETER_ACCEPTED) {
                QCoreApplication::quit();
                return;
            }
            m_busy = false;
            if (result == GREETER_NAME_TAKEN || result == GREETER_RENAME_FAILED) {
                setError(result == GREETER_NAME_TAKEN ? QStringLiteral("此用户名已被占用，请换一个。")
                                                      : QStringLiteral("无法设置用户名，请重试。"), true);
                return;
            }
            setError(m_setup ? QStringLiteral("无法设置密码，请重试。")
                             : QStringLiteral("密码不正确，请重试。"));
        });
    }

    bool setup() const { return m_setup; }
    QString account() const { return m_account; }
    bool nameError() const { return m_nameError; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }

    // Returns true once the authenticated broker owns this attempt.
    Q_INVOKABLE bool submit(const QString &username, const QString &password, const QString &confirmation)
    {
        if (m_busy)
            return false;
        QByteArray name = username.toUtf8();
        if (m_setup && !greeter_name_valid(name.constData(), size_t(name.size()))) {
            if (name.isEmpty())
                setError(QStringLiteral("请输入用户名。"), true);
            else if (name.front() < 'a' || name.front() > 'z')
                setError(QStringLiteral("用户名需以小写字母开头。"), true);
            else if (name.size() > GREETER_NAME_MAX)
                setError(QStringLiteral("用户名最多 %1 个字符。").arg(GREETER_NAME_MAX), true);
            else
                setError(QStringLiteral("仅可使用小写字母、数字、下划线和短横线。"), true);
            return false;
        }
        if (m_setup && password != confirmation) {
            setError(QStringLiteral("两次输入的密码不一致。"));
            return false;
        }

        QByteArray secret = password.toUtf8();
        const bool valid = greeter_secret_valid(secret.constData(), size_t(secret.size()),
                                                 m_setup ? GREETER_SETUP : GREETER_LOGIN);
        if (!valid) {
            explicit_bzero(secret.data(), size_t(secret.size()));
            if (secret.isEmpty())
                setError(QStringLiteral("请输入密码。"));
            else if (secret.size() > GREETER_SECRET_MAX)
                setError(QStringLiteral("密码不能超过 %1 个 UTF-8 字节。").arg(GREETER_SECRET_MAX));
            else
                setError(QStringLiteral("密码不能包含控制字符。"));
            return false;
        }

        iovec parts[] = {{name.data(), size_t(name.size()) + 1},
                         {secret.data(), size_t(secret.size())}};
        msghdr message{};
        message.msg_iov = m_setup ? parts : parts + 1;
        message.msg_iovlen = m_setup ? 2 : 1;
        const qint64 written = sendmsg(GREETER_AUTH_FD, &message, MSG_NOSIGNAL);
        explicit_bzero(secret.data(), size_t(secret.size()));
        if (written != secret.size() + (m_setup ? name.size() + 1 : 0)) {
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
    void setError(const QString &error, bool nameError = false)
    {
        m_error = error;
        m_nameError = nameError;
        emit stateChanged();
    }

    bool m_setup;
    QString m_account;
    bool m_nameError = false;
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
    const auto arguments = app.arguments();
    if (arguments.size() != 3)
        return 1;
    const bool media = arguments.at(1) == QStringLiteral("--install");
    std::unique_ptr<QObject> controller;
    if (media)
        controller = std::make_unique<Installer>();
    else
        controller = std::make_unique<Login>(arguments.at(1) == QStringLiteral("--setup"), arguments.at(2));
    QQuickView view;
    view.setFlags(Qt::Window | Qt::FramelessWindowHint);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.rootContext()->setContextProperty(media ? QStringLiteral("installer") : QStringLiteral("login"),
                                           controller.get());
    view.setSource(QUrl(media ? QStringLiteral("qrc:/greeter/Installer.qml") : QStringLiteral("qrc:/greeter/Greeter.qml")));
    if (view.status() == QQuickView::Error)
        return 1;
    view.showFullScreen();
    GreeterPointer pointer(view);
    return app.exec();
}

#include "main.moc"
