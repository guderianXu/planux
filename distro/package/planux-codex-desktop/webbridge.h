#pragma once
#include "services.h"
#include <QLocalServer>
#include <QLocalSocket>
#include <cstdio>
#include <unistd.h>
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QTimer>

class WebBridge final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int port READ port NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
public:
    WebBridge()
    {
        worker.setStandardErrorFile(QProcess::nullDevice());
        connect(&worker, &QProcess::readyReadStandardOutput, this, [this] {
            while (worker.canReadLine()) {
                const auto msg = QJsonDocument::fromJson(worker.readLine()).object();
                if (msg.contains("key")) {
                    key = msg["key"].toString();
                    QSettings().setValue("webPort", listenPort);
                    emit changed();
                } else if (msg.contains("error")) {
                    problem = msg["error"].toString();
                    emit changed();
                } else if (ready() && msg.contains("id")) {
                    emit request(msg["id"].toInt(), msg["body"].toObject().toVariantMap());
                }
            }
        });
        connect(&worker, &QProcess::finished, this, [this] {
            if (!stopping && problem.isEmpty()) problem = tr("网页服务已断开");
            clear();
        });
        connect(&worker, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) {
                problem = tr("无法启动 Python 网页服务");
                clear();
            }
        });
    }
    ~WebBridge() override { stop(); }
    bool active() const { return worker.state() != QProcess::NotRunning; }
    bool ready() const { return active() && !key.isEmpty() && !stopping; }
    QString error() const { return problem; }
    int port() const { return listenPort; }
    QString address() const { return endpoint; }
    Q_INVOKABLE void start(int port, bool network, const QString &cert, const QString &pem)
    {
        if (active() || port < 1024 || port > 65535) return;
        problem.clear();
        stopping = false;
        listenPort = port;
        endpoint = (network ? QStringLiteral("https://<主机名>:") : QStringLiteral("http://127.0.0.1:"))
                   + QString::number(port);
        // The helper receives only its own configuration and the displayed
        // session state. Do not inherit the user's Codex environment.
        QProcessEnvironment env;
        env.insert("PATH", "/usr/bin:/bin");
        env.insert("LANG", "C.UTF-8");
        worker.setProcessEnvironment(env);
        worker.setWorkingDirectory(CODEX_WEB_DIR);
        worker.start("/usr/bin/python3", {"-I", "-u", CODEX_WEB_DIR "/server.py"});
        write({{"port", port}, {"network", network}, {"cert", cert}, {"pem", pem}});
        emit changed();
    }
    Q_INVOKABLE void copyKey()
    {
        if (ready()) QGuiApplication::clipboard()->setText(key);
    }
    QString accessKey() const { return key; }
    Q_INVOKABLE void stop()
    {
        if (!active()) return;
        stopping = true;
        worker.closeWriteChannel();
        if (!worker.waitForFinished(600)) {
            worker.kill();
            worker.waitForFinished(600);
        }
    }
    Q_INVOKABLE void reply(int id, const QVariantMap &result)
    {
        if (ready()) write({{"id",id}, {"result",QJsonObject::fromVariantMap(result)}});
    }
signals:
    void changed();
    void request(int id, const QVariantMap &body);
private:
    void write(const QJsonObject &msg)
    {
        worker.write(QJsonDocument(msg).toJson(QJsonDocument::Compact) + '\n');
    }
    void clear()
    {
        key.clear();
        endpoint.clear();
        emit changed();
    }
    QProcess worker;
    int listenPort = QSettings().value("webPort", 8765).toInt();
    QString key, endpoint, problem;
    bool stopping = false;
};

// A user-only Unix socket lets a newly opened desktop manage the independent
// service. No pairing key is persisted in settings or command-line arguments.
class WebControl final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int port READ port NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
public:
    WebControl()
    {
        connect(&socket, &QLocalSocket::readyRead, this, [this] {
            while (socket.canReadLine()) {
                auto data = QJsonDocument::fromJson(socket.readLine()).object();
                key = data["key"].toString();
                endpoint = data["address"].toString();
                problem = data["error"].toString();
                listenPort = data["port"].toInt();
                starting = false;
                emit changed();
            }
        });
        connect(&socket, &QLocalSocket::disconnected, this, [this] {
            key.clear();
            endpoint.clear();
            emit changed();
        });
        connect(&retry, &QTimer::timeout, this, [this] {
            if (!starting || --attempts <= 0) {
                retry.stop();
                if (starting) { starting = false; problem = tr("无法启动网页服务，请检查安装和端口"); emit changed(); }
            } else reconnect();
        });
    }
    ~WebControl() override
    {
        // QLocalSocket emits disconnected from its destructor. Disconnect while
        // our state is still alive, without stopping the separate service.
        disconnect(&socket, nullptr, this, nullptr);
        socket.abort();
    }
    static QString path() { return privatePath("web.sock"); }
    bool active() const { return starting || socket.state() == QLocalSocket::ConnectedState; }
    bool ready() const { return active() && !key.isEmpty(); }
    QString error() const { return problem; }
    int port() const { return listenPort; }
    QString address() const { return endpoint; }
    Q_INVOKABLE void reconnect()
    {
        if (socket.state() == QLocalSocket::UnconnectedState)
            socket.connectToServer(path());
    }
    Q_INVOKABLE void start(int port, bool network, const QString &cert, const QString &pem)
    {
        if (active()) return;
        problem.clear();
        QProcess process;
        process.setProgram(QCoreApplication::applicationFilePath());
        QStringList args{"--web", QString::number(port)};
        if (network) args << cert << pem;
        process.setArguments(args);
        process.setStandardInputFile(QProcess::nullDevice());
        process.setStandardOutputFile(QProcess::nullDevice());
        process.setStandardErrorFile(QProcess::nullDevice());
        starting = process.startDetached();
        if (!starting) problem = tr("无法启动网页服务");
        else { attempts = 50; retry.start(120); }
        emit changed();
    }
    Q_INVOKABLE void stop() { if (ready()) socket.write("stop\n"); }
    Q_INVOKABLE void copyKey() { if (ready()) QGuiApplication::clipboard()->setText(key); }
signals:
    void changed();
private:
    QLocalSocket socket;
    QTimer retry;
    int attempts = 0, listenPort = QSettings().value("webPort", 8765).toInt();
    QString key, endpoint, problem;
    bool starting = false;
};

class WebHost final : public QObject {
public:
    bool listen(WebBridge &web)
    {
        if (!lock.tryLock()) return false;
        QLocalServer::removeServer(WebControl::path());
        server.setSocketOptions(QLocalServer::UserAccessOption);
        if (!server.listen(WebControl::path())) return false;
        connect(&server, &QLocalServer::newConnection, this, [this, &web] {
            while (auto *socket = server.nextPendingConnection()) {
                auto update = [socket, &web] {
                    QJsonObject data{{"key",web.accessKey()},{"port",web.port()},
                        {"address",web.address()},{"error",web.error()}};
                    socket->write(QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n');
                    socket->flush();
                };
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QLocalSocket::readyRead, socket, [socket] {
                    if (socket->canReadLine() && socket->readLine() == "stop\n") QCoreApplication::quit();
                });
                connect(&web, &WebBridge::changed, socket, update);
                update();
            }
        });
        connect(&web, &WebBridge::changed, this, [&web] {
            if (web.ready() && isatty(STDOUT_FILENO)) {
                fprintf(stdout, "%s\n%s\n", qPrintable(web.address()), qPrintable(web.accessKey()));
                fflush(stdout);
            }
            if (!web.active()) {
                if (!web.error().isEmpty()) fprintf(stderr, "%s\n", qPrintable(web.error()));
                QTimer::singleShot(600, qApp, [] { QCoreApplication::exit(1); });
            }
        });
        return true;
    }
private:
    QLockFile lock{privatePath("web.lock")};
    QLocalServer server;
};
