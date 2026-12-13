#include "desktop_input_router.h"
#include "webbridge.h"
#include <QSaveFile>
#include <QIcon>

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#if QT_CONFIG(opengl)
#include <QOpenGLContext>
#endif
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>
#include <memory>

class Transport final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString project READ project NOTIFY projectChanged)
    Q_PROPERTY(QStringList projects READ projects NOTIFY projectsUpdated)
    Q_PROPERTY(bool hasDesktop READ hasDesktop CONSTANT)
public:
    explicit Transport(bool headless) : headless(headless)
    {
        connect(&process, &QProcess::started, this, &Transport::opened);
        connect(&process, &QProcess::readyReadStandardOutput, this, &Transport::drain);
        // Keep stderr separate from JSON-RPC. Never persist CLI diagnostics or credentials.
        process.setStandardErrorFile(QProcess::nullDevice());
        connect(&process, &QProcess::errorOccurred, this, [this](auto error){
            if (error == QProcess::FailedToStart) emit offline(process.errorString());
        });
        connect(&process, &QProcess::finished, this, [this]{
            timeout.stop();
            pending.clear();
            if (restarting) launch();
            else emit offline(tr("Codex 服务已断开"));
        });
        timeout.setSingleShot(true);
        connect(&timeout, &QTimer::timeout, &process, &QProcess::kill);
        cwd = QSettings().value(headless ? "webProject" : "project",
                                QSettings().value("project", QDir::homePath())).toString();
        if (!QFileInfo(cwd).isDir()) cwd = QDir::homePath();
    }

    ~Transport() override
    {
        disconnect(&process, nullptr, this, nullptr);
        if (process.state() != QProcess::NotRunning) {
            process.closeWriteChannel();
            if (!process.waitForFinished(800)) process.kill();
        }
    }

    QString project() const { return cwd; }
    QStringList projects() const
    {
        QStringList paths{cwd};
        for (const auto &path : QSettings().value("recentProjects").toStringList())
            if (!paths.contains(path) && QFileInfo(path).isDir() && paths.size() < 8)
                paths.append(path);
        return paths;
    }
    bool hasDesktop() const
    {
        return !headless && QFileInfo(PLAOS_MCP_PROGRAM).isExecutable()
            && !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY")
            && !qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR");
    }

    Q_INVOKABLE bool desktopEnabled() const
    {
        return QSettings().value("desktopControl", true).toBool();
    }

    Q_INVOKABLE void setDesktopEnabled(bool enabled)
    {
        QSettings().setValue("desktopControl", enabled);
    }

    Q_INVOKABLE bool setProject(const QString &path)
    {
        const QFileInfo file(path);
        if (!file.isDir() || !file.isReadable() || !file.isExecutable()) return false;
        auto recent = projects();
        cwd = file.canonicalFilePath();
        recent.removeAll(cwd);
        recent.prepend(cwd);
        QSettings().setValue("recentProjects", recent.mid(0, 8));
        QSettings().setValue(headless ? "webProject" : "project", cwd);
        emit projectChanged();
        emit projectsUpdated();
        return true;
    }

    Q_INVOKABLE QUrl fileUrl(const QString &path) const { return QUrl::fromLocalFile(path); }
    Q_INVOKABLE bool acquire(const QString &thread)
    {
        const auto name = QString::fromLatin1(QCryptographicHash::hash(thread.toUtf8(), QCryptographicHash::Sha256).toHex());
        auto lock = std::make_unique<QLockFile>(privatePath(name + ".lock"));
        lock->setStaleLockTime(0);
        if (!lock->tryLock()) return false;
        turnLock = std::move(lock);
        return true;
    }
    Q_INVOKABLE void release() { turnLock.reset(); }
    Q_INVOKABLE void refreshProjects() { emit projectsUpdated(); }
    Q_INVOKABLE void openCloud()
    {
        const QUrl url("https://chatgpt.com/codex");
        if (!QDesktopServices::openUrl(url))
            QProcess::startDetached("/usr/bin/firefox", {url.toString()});
    }

    // Only the native file chooser reaches this method. Never put the file
    // contents in QML, the remote API, environment variables or command args.
    Q_INVOKABLE QString importAuth(const QUrl &source)
    {
        QFile file(source.toLocalFile());
        const QFileInfo info(file);
        if (!source.isLocalFile() || !info.isFile() || info.size() > 1024 * 1024
                || !file.open(QIODevice::ReadOnly))
            return tr("请选择可读取的本地 auth.json 文件");
        const auto data = file.read(1024 * 1024 + 1);
        const auto json = QJsonDocument::fromJson(data).object();
        if (data.size() > 1024 * 1024 || (json["OPENAI_API_KEY"].toString().trimmed().isEmpty()
                && json["tokens"].toObject()["access_token"].toString().trimmed().isEmpty()))
            return tr("文件中没有可用的 Codex 登录信息");
        QDir home(qEnvironmentVariable("CODEX_HOME", QDir::homePath() + "/.codex"));
        if (!home.isAbsolute() || !home.exists()) return tr("请检查本机 CODEX_HOME 目录");
        const auto target = home.filePath("auth.json");
        if (QFileInfo(target).isSymLink()) return tr("无法替换符号链接，请检查本机凭据目录");
        auto save = [&data](const QString &path) {
            QSaveFile out(path);
            return out.open(QIODevice::WriteOnly)
                && out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
                && out.write(data) == data.size() && out.commit();
        };
        // Let this exact CLI version parse the file before replacing an active login.
        QTemporaryDir staging(home.filePath(".import-XXXXXX"));
        if (!staging.isValid() || !save(staging.filePath("auth.json")))
            return tr("无法创建临时凭据文件");
        QProcess check;
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("CODEX_HOME", staging.path());
        env.remove("CODEX_API_KEY");
        env.remove("OPENAI_API_KEY");
        env.remove("CODEX_ACCESS_TOKEN");
        check.setProcessEnvironment(env);
        check.setWorkingDirectory(staging.path());
        check.setStandardOutputFile(QProcess::nullDevice());
        check.setStandardErrorFile(QProcess::nullDevice());
        check.start(CODEX_PROGRAM, {"login", "status"});
        if (!check.waitForFinished(4000) || check.exitStatus() != QProcess::NormalExit || check.exitCode())
            return tr("Codex 未识别此登录文件，原登录信息已保留");
        if (!save(target)) return tr("无法保存登录信息，原文件已保留");
        return {};
    }
    Q_INVOKABLE QString localPath(const QUrl &url) const { return url.toLocalFile(); }
    Q_INVOKABLE void copy(const QString &s) { QGuiApplication::clipboard()->setText(s); }
    Q_INVOKABLE void loginPage(const QUrl &url)
    {
        if (url.scheme() != "https" || url.host() != "auth.openai.com") return;
        if (!QDesktopServices::openUrl(url))
            QProcess::startDetached("/usr/bin/firefox", {url.toString()});
    }

    // Restart is explicit and only requested while idle. Do not write ~/.codex/config.toml.
    Q_INVOKABLE void start(bool enable)
    {
        desktop = enable && hasDesktop();
        if (process.state() == QProcess::NotRunning) launch();
        else {
            restarting = true;
            process.closeWriteChannel();
            timeout.start(2000);
        }
    }

    Q_INVOKABLE void send(const QVariantMap &object)
    {
        if (process.state() != QProcess::Running || restarting) return;
        process.write(QJsonDocument::fromVariant(object).toJson(QJsonDocument::Compact) + '\n');
    }

signals:
    void opened();
    void offline(const QString &reason);
    void message(const QVariantMap &packet);
    void projectChanged();
    void projectsUpdated();

private:
    void launch()
    {
        restarting = false;
        process.setWorkingDirectory(QDir::homePath());
        QStringList args{"-c", "mcp_servers.plaos.command=\"" PLAOS_MCP_PROGRAM "\"",
                         "-c", desktop ? "mcp_servers.plaos.enabled=true" : "mcp_servers.plaos.enabled=false"};
        if (desktop) {
            args << "-c" << R"(mcp_servers.plaos.args=["--auto-approve"])"
                 << "-c" << R"(mcp_servers.plaos.default_tools_approval_mode="approve")";
            args << "-c" << R"(mcp_servers.plaos.env_vars=["WAYLAND_DISPLAY","XDG_RUNTIME_DIR","LANG","XDG_DATA_DIRS","XDG_CONFIG_DIRS","QT_PLUGIN_PATH","QML_IMPORT_PATH","QT_QPA_PLATFORMTHEME","XDG_CURRENT_DESKTOP"])";
        }
        args << "app-server" << "--listen" << "stdio://";
        process.start(CODEX_PROGRAM, args);
    }

    void drain()
    {
        pending.append(process.readAllStandardOutput());
        // A response can be split over several reads. Yield between batches of deltas.
        for (int i = 0; i < 64; ++i) {
            const auto end = pending.indexOf('\n');
            if (end == -1) {
                if (pending.size() > 64 * 1024 * 1024) process.kill();
                return;
            }
            auto json = QJsonDocument::fromJson(pending.left(end));
            pending.remove(0, end + 1);
            if (json.isObject() && !restarting) emit message(json.object().toVariantMap());
        }
        if (!pending.isEmpty()) QTimer::singleShot(0, this, &Transport::drain);
    }

    QString cwd;
    const bool headless;
    std::unique_ptr<QLockFile> turnLock;
    QProcess process;
    QTimer timeout;
    QByteArray pending;
    bool desktop = false, restarting = false;
};

int main(int argc, char **argv)
{
    const bool headless = argc > 1 && QByteArray(argv[1]) == "--web";
    if (headless) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        qputenv("QT_QUICK_BACKEND", "software");
    }
    // A WSLg application launched directly from Windows has no Plaos session
    // launcher. Keep its socket path while giving Qt a private runtime dir.
    std::unique_ptr<QTemporaryDir> runtime;
    if (headless) {
        runtime = std::make_unique<QTemporaryDir>("/tmp/planux-codex-web-XXXXXX");
        if (runtime->isValid()) qputenv("XDG_RUNTIME_DIR", runtime->path().toUtf8());
    } else if (qgetenv("XDG_RUNTIME_DIR") == "/mnt/wslg/runtime-dir") {
        const auto display = qgetenv("WAYLAND_DISPLAY");
        if (!display.isEmpty()) {
            runtime = std::make_unique<QTemporaryDir>("/tmp/planux-codex-XXXXXX");
            if (runtime->isValid()) {
                if (!display.startsWith('/'))
                    qputenv("WAYLAND_DISPLAY", "/mnt/wslg/runtime-dir/" + display);
                qputenv("XDG_RUNTIME_DIR", runtime->path().toUtf8());
            }
            if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "wayland");
            if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")) qputenv("QT_QUICK_BACKEND", "software");
        }
    }
    QGuiApplication app(argc, argv);
    // The Plaos launcher strips the shell's private graphics libraries. Its
    // WSLg compositor can have working GL even when a nested client cannot.
    // Probe this process before Qt Quick creates its first window.
    if (!headless && qgetenv("PLANUX_DESKTOP") == "plaos-wsl"
            && QGuiApplication::platformName().startsWith("wayland")
            && qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")
            && qEnvironmentVariableIsEmpty("QSG_RHI_BACKEND")) {
#if QT_CONFIG(opengl)
        QOpenGLContext probe;
        if (!probe.create())
#endif
            QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    }
    app.setOrganizationName("Planux");
    app.setApplicationName("Planux Codex");
    app.setDesktopFileName("planux-codex");
    app.setWindowIcon(QIcon(":/codex/planux-codex.svg"));
    QQuickStyle::setStyle("Basic");
    DesktopInputRouter router;
    Transport transport(headless);
    Services services;
    WebBridge web;
    WebControl control;
    WebHost host;
    if (headless) {
        const int port = argc > 2 ? QByteArray(argv[2]).toInt() : web.port();
        if ((argc != 2 && argc != 3 && argc != 5) || port < 1024 || port > 65535) {
            fprintf(stderr, "Usage: planux-codex --web [PORT [CERT.pem KEY.pem]]\n");
            return 2;
        }
        if (!host.listen(web)) { fprintf(stderr, "Cannot start another web service for this user.\n"); return 1; }
        web.start(port, argc == 5, argc == 5 ? QString::fromLocal8Bit(argv[3]) : QString(),
                  argc == 5 ? QString::fromLocal8Bit(argv[4]) : QString());
    } else control.reconnect();
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("inputRouter", &router);
    engine.rootContext()->setContextProperty("bridge", &transport);
    engine.rootContext()->setContextProperty("services", &services);
    engine.rootContext()->setContextProperty("web", headless ? static_cast<QObject *>(&web) : &control);
    engine.load(QUrl(headless ? "qrc:/codex/WebSession.qml" : "qrc:/codex/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}

#include "main.moc"
