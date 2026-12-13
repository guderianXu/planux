#include <gio/gio.h>
#include "desktop_input_router.h"
#include "PlanuxFileDialogs.h"
#include "PlanuxFinder.h"
#include "webbridge.h"
#include "photos.h"
#include <QSaveFile>
#include <QScopeGuard>
#include <QIcon>
#include <QFontDatabase>
#include <QQuickTextDocument>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

class Transport final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString systemScheme READ systemScheme NOTIFY systemSchemeChanged)
    Q_PROPERTY(QString project READ project NOTIFY projectChanged)
    Q_PROPERTY(QStringList projects READ projects NOTIFY projectsUpdated)
    Q_PROPERTY(bool hasDesktop READ hasDesktop CONSTANT)
    Q_PROPERTY(bool authReady READ authReady NOTIFY authPasteChanged)
public:
    explicit Transport(bool headless) : headless(headless)
    {
        // Plaos writes the desktop preference here, including on Wayland
        // sessions where Qt's platform theme only supplies a light palette.
        if (!headless) {
            auto *source = g_settings_schema_source_get_default();
            auto *schema = source ? g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE) : nullptr;
            if (schema && g_settings_schema_has_key(schema, "color-scheme")) {
                desktopSettings = g_settings_new_full(schema, nullptr, nullptr);
                g_signal_connect(desktopSettings, "changed::color-scheme",
                                 G_CALLBACK(schemeChanged), this);
            }
            if (schema) g_settings_schema_unref(schema);
        }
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
        if (desktopSettings) {
            g_signal_handlers_disconnect_by_data(desktopSettings, this);
            g_object_unref(desktopSettings);
        }
        discardAuth();
        disconnect(&process, nullptr, this, nullptr);
        if (process.state() != QProcess::NotRunning) {
            process.closeWriteChannel();
            if (!process.waitForFinished(800)) process.kill();
        }
    }

    QString systemScheme() const {
        if (!desktopSettings) return {};
        auto *value = g_settings_get_string(desktopSettings, "color-scheme");
        const QString scheme = QString::fromUtf8(value);
        g_free(value);
        return scheme;
    }
    Q_INVOKABLE QVariantMap appearanceSettings() const {
        return QSettings().value("appearance").toMap();
    }
    Q_INVOKABLE bool saveAppearance(const QVariantMap &options) {
        QSettings settings;
        settings.setValue("appearance", options);
        settings.sync();
        return settings.status() == QSettings::NoError;
    }

    QString project() const { return cwd; }
    Q_INVOKABLE QString projectPath(const QString &path) const { return QDir::cleanPath(path); }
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
    // Independent keys let the web host and desktop update different entries
    // without overwriting one another's sidebar changes.
    Q_INVOKABLE QVariantMap sidebarPreferences() const
    {
        QSettings settings;
        settings.sync();
        settings.beginGroup("sidebar");
        QVariantMap result;
        for (const auto &key : settings.childKeys())
            result.insert(QUrl::fromPercentEncoding(key.toUtf8()), settings.value(key));
        return result;
    }
    Q_INVOKABLE bool saveSidebarPreference(const QString &key, const QVariant &value)
    {
        QSettings settings;
        const auto path = "sidebar/" + QString::fromLatin1(QUrl::toPercentEncoding(key));
        if (value.toString().isEmpty()) settings.remove(path);
        else settings.setValue(path, value.toString());
        settings.sync();
        return settings.status() == QSettings::NoError;
    }
    Q_INVOKABLE void openCloud()
    {
        const QUrl url("https://chatgpt.com/codex");
        if (!QDesktopServices::openUrl(url))
            QProcess::startDetached("/usr/bin/firefox", {url.toString()});
    }

    // Only a paste action in the native login form reads the clipboard. Keep
    // the confirmed snapshot out of QML, app-server messages and command args.
    bool authReady() const { return !pastedAuth.isEmpty(); }
    Q_INVOKABLE void discardAuth()
    {
        if (!authReady()) return;
        pastedAuth.fill('\0');
        pastedAuth.clear();
        emit authPasteChanged();
    }
    Q_INVOKABLE QString pasteAuth()
    {
        discardAuth();
        if (headless) return tr("请在本机登录");
        const auto text = QGuiApplication::clipboard()->text();
        if (text.trimmed().isEmpty()) return tr("请先复制 auth.json 的完整文本");
        constexpr int limit = 1024 * 1024;
        if (text.size() > limit) return tr("登录文本不能超过 1 MiB");
        auto data = text.toUtf8();
        if (data.size() > limit) return tr("登录文本不能超过 1 MiB");
        const auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) return tr("JSON 格式有误，请复制完整的 auth.json 内容");
        const auto json = doc.object();
        if (json["OPENAI_API_KEY"].toString().trimmed().isEmpty()
                && json["tokens"].toObject()["access_token"].toString().trimmed().isEmpty())
            return tr("这段 JSON 中没有可用的 Codex 登录信息");
        pastedAuth = std::move(data);
        emit authPasteChanged();
        return {};
    }
    Q_INVOKABLE QString applyPastedAuth()
    {
        if (headless || !authReady()) return tr("请重新粘贴 auth.json 内容");
        const auto cleanup = qScopeGuard([this] { discardAuth(); });
        const auto &data = pastedAuth;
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
            return tr("Codex 未识别粘贴的内容，原登录信息已保留");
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

    // Keep the native read-only editor for selection, Markdown and clipboard
    // support. Set block metrics without rewriting the message as HTML.
    Q_INVOKABLE void styleReply(QQuickTextDocument *quick, int size)
    {
        QTextDocument *doc = quick ? quick->textDocument() : nullptr;
        if (!doc) return;
        doc->setIndentWidth(size * 1.55);
        for (auto block = doc->begin(); block.isValid(); block = block.next()) {
            auto fmt = block.blockFormat();
            const bool heading = fmt.headingLevel() > 0;
            const bool list = block.textList();
            const bool first = block == doc->begin();
            const bool last = !block.next().isValid();
            fmt.setLineHeight(size * (heading ? 1.95 : 1.68), QTextBlockFormat::MinimumHeight);
            fmt.setTopMargin(first ? 0 : heading ? size * .75 : 0);
            fmt.setBottomMargin(last ? 0 : size * (list && block.next().textList() ? .12 : .48));
            if (block.blockFormat() != fmt) QTextCursor(block).setBlockFormat(fmt);
        }
    }

    Q_INVOKABLE void watchComposer(QObject *editor)
    {
        editor->installEventFilter(this);
    }

signals:
    void systemSchemeChanged();
    void composerReturn(bool newline);
    void authPasteChanged();
    void opened();
    void offline(const QString &reason);
    void message(const QVariantMap &packet);
    void projectChanged();
    void projectsUpdated();

private:
    GSettings *desktopSettings = nullptr;
    static void schemeChanged(GSettings *, gchar *, gpointer data) {
        emit static_cast<Transport *>(data)->systemSchemeChanged();
    }
    bool eventFilter(QObject *editor, QEvent *event) override
    {
        Qt::KeyboardModifiers modifiers;
        if (event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() != Qt::Key_Return && key->key() != Qt::Key_Enter) return false;
            if (key->isAutoRepeat()) return true;
            // IMEs can leave composition attributes active even after committing text.
            if (!editor->property("preeditText").toString().isEmpty()) {
                QGuiApplication::inputMethod()->commit();
                return true;
            }
            modifiers = key->modifiers();
        } else if (event->type() == QEvent::InputMethod) {
            // Some keyboards deliver Return as a standalone committed line break.
            auto *input = static_cast<QInputMethodEvent *>(event);
            const auto text = input->commitString();
            if ((text != "\n" && text != "\r" && text != "\r\n") || input->replacementLength()
                || input->replacementStart() || !input->preeditString().isEmpty()
                || !editor->property("preeditText").toString().isEmpty()) return false;
            modifiers = QGuiApplication::keyboardModifiers();
        } else {
            return false;
        }
        event->accept();
        emit composerReturn(modifiers.testFlag(Qt::ShiftModifier));
        return true;
    }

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
    QByteArray pastedAuth;
    bool desktop = false, restarting = false;
};

int main(int argc, char **argv)
{
    const bool headless = argc > 1 && QByteArray(argv[1]) == "--web";
    if (headless) qputenv("QT_QPA_PLATFORM", "offscreen");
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
        }
    }
    if (!headless) PlanuxFileDialogs::configure();
    QGuiApplication app(argc, argv);
    app.setOrganizationName("Planux");
    app.setApplicationName("Planux Codex");
    app.setDesktopFileName("planux-codex");
    app.setWindowIcon(QIcon(":/codex/planux-codex.svg"));
    if (!headless) {
        const auto families = QFontDatabase::families();
        QFont ui = app.font();
        if (families.contains("Inter")) ui.setFamily("Inter");
        ui.setHintingPreference(QFont::PreferVerticalHinting);
        app.setFont(ui);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        if (families.contains("Noto Sans CJK SC"))
            QFontDatabase::addApplicationFallbackFontFamily(QChar::Script_Han, "Noto Sans CJK SC");
#endif
    }
    QQuickStyle::setStyle("Basic");
    DesktopInputRouter router;
    Transport transport(headless);
    PlanuxFinder finder;
    Services services;
    Photos photos;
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
    engine.rootContext()->setContextProperty("planuxFinder", &finder);
    engine.rootContext()->setContextProperty("services", &services);
    engine.rootContext()->setContextProperty("photos", &photos);
    engine.rootContext()->setContextProperty("web", headless ? static_cast<QObject *>(&web) : &control);
    engine.load(QUrl(headless ? "qrc:/codex/WebSession.qml" : "qrc:/codex/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    return app.exec();
}

#include "main.moc"
