#pragma once
#include <QtNetwork>
#include <optional>
#include "ProxyLease.h"
#include "core/CoreRecovery.h"
#include "core/LogBook.h"

class Controller : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool configured READ configured NOTIFY changed)
    Q_PROPERTY(QString status MEMBER status NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
#ifdef Q_OS_WIN
    bool tunConflict() const;
    void verifyTun(quint64 epoch, int retries);
    bool tunFailed = false;
    void initializeWindowsTun();
#endif
    Q_PROPERTY(bool tunAvailable MEMBER tunAvailable NOTIFY changed)
    Q_PROPERTY(bool tun MEMBER tun NOTIFY changed)
    QVariantMap nodeInfo;
    Q_PROPERTY(QVariantMap nodeInfo MEMBER nodeInfo NOTIFY changed)
    Q_PROPERTY(QVariantList groups MEMBER groups NOTIFY changed)
    Q_PROPERTY(QString mode MEMBER mode NOTIFY changed)
    Q_PROPERTY(QString subscription READ subscription NOTIFY changed)
    QNetworkAccessManager net;
    QDir dir{QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)};
    SessionProxyStore proxyStore;
    std::unique_ptr<ProxyLease> lease;
    Q_PROPERTY(bool systemProxy READ systemProxy NOTIFY changed)
    Q_PROPERTY(bool backgroundAvailable MEMBER backgroundAvailable NOTIFY changed)
    bool systemProxy() const { return lease && lease->active(); }
    bool backgroundAvailable = false;
    Q_PROPERTY(int interval READ interval NOTIFY profilesChanged)
    int interval() const { return entry(active)["interval"].toInt(1440); }
    QTimer schedule;
    bool windowVisible = true;
    qint64 retryAfter = 0;
    bool due(qint64 now) const;
    void armSchedule();
    void checkSchedule();
    Q_PROPERTY(QVariantMap stats MEMBER stats NOTIFY statsChanged)
    Q_PROPERTY(QJsonArray sessions MEMBER sessions NOTIFY statsChanged)
    Q_PROPERTY(QJsonArray rules MEMBER rules NOTIFY rulesChanged)
    Q_PROPERTY(QString ruleState MEMBER ruleState NOTIFY rulesChanged)
    Q_PROPERTY(QString systemInfo READ systemInfo CONSTANT)
    Q_PROPERTY(QString version MEMBER version NOTIFY changed)
    QJsonArray sessions, rules;
    QString ruleState, version;
    QString systemInfo() const {
        return QSysInfo::prettyProductName() + " · " + QSysInfo::currentCpuArchitecture();
    }
    QElapsedTimer uptime;
    quint64 generation = 0;
    QVariantMap stats;
    QTimer meter;
    Q_PROPERTY(bool sessionReducedMotion MEMBER sessionReducedMotion NOTIFY motionChanged)
    bool sessionReducedMotion = false;
    void watchMotionPreference();
    QElapsedTimer elapsed;
    qint64 lastUp = -1, lastDown = -1;
    QPointer<QNetworkReply> sample;
    void measure();
    Q_PROPERTY(int mixedPort MEMBER mixedPort NOTIFY changed)
    int mixedPort = 7897;
    Q_PROPERTY(QVariantMap options READ coreOptions NOTIFY changed)
    QVariantMap options{{"ipv6", false}, {"unified-delay", true}, {"log-level", "info"}, {"resolver", ""},
                        {"tcp-concurrent", false}, {"find-process-mode", "strict"},
                        {"stack", "default"}, {"mtu", "auto"}};
    QVariantMap coreOptions() const { return options; }
    Q_PROPERTY(bool autostart MEMBER autostart NOTIFY changed)
    bool autostart = false;
    void readPreferences();
    static bool validOption(const QString &key, const QVariant &value);
    Q_PROPERTY(bool lite MEMBER lite NOTIFY changed)
    bool lite = false;
    Q_PROPERTY(QString notice MEMBER notice NOTIFY noticeChanged)
    QString notice;
    void notify(const QString &text) { notice = text; emit noticeChanged(); }
    bool logPending = false;
    Q_PROPERTY(bool logPending MEMBER logPending NOTIFY changed)
    QString endpoint;
    bool stopping = false;
    CoreRecovery recovery;
    bool closing = false;
    Q_PROPERTY(bool recovering READ recovering NOTIFY changed)
    LogBook logs;
    Q_PROPERTY(LogBook *logs READ logModel CONSTANT)
    LogBook *logModel() { return &logs; }
    QProcess core, validator;
    QTimer refresh, startup;
    QString secret = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString status = "尚未启动", mode = "rule";
    bool tunAvailable = false, tun = false, busy = false;
    QVariantList groups;
    QByteArray pending;
    int attempts = 0;
#ifdef Q_OS_WIN
    const QString binary = QCoreApplication::applicationDirPath() + "/verge-mihomo.exe";
#else
    const QString binary = []() -> QString {
        for (auto path : {"/usr/bin/verge-mihomo", "/usr/bin/mihomo", "/usr/local/bin/mihomo"})
            if (QFileInfo(path).isExecutable())
                return path;
        return QStandardPaths::findExecutable("mihomo");
    }();
#endif
    QByteArray read(QString name) const;
    bool save(QString name, const QByteArray &data);
    std::optional<bool> requestedTun;
    void finish(QString message) {
        requestedTun.reset();
        busy = false;
        status = message;
        emit changed();
    }
    bool hot = false, uncertain = false;
    QString localName;
    void restoreProfile();
    void launch();
    void applyRunning();
    void request(QString path, QByteArray method = "GET", QJsonObject body = {});
    Q_PROPERTY(int probeTotal MEMBER probeTotal NOTIFY probeChanged)
    Q_PROPERTY(int probeDone READ probeDone NOTIFY probeChanged)

    Q_PROPERTY(QVariantMap latency MEMBER latency NOTIFY probeChanged)
    QVariantMap latency;
    int probeTotal = 0;
    QStringList probing;
    QHash<QString, QNetworkReply *> probeReplies;
    QMap<QString, int> results;
    int probeDone() const { return results.size(); }
    void dispatchProbe();
    // Commit together so latency sorting never moves tiles under the pointer mid-batch.
    void finishProbe();

  public:
    Q_INVOKABLE void cancelProbe();
    Q_INVOKABLE void cancelNodeProbe(const QString &name);
    Q_INVOKABLE void probe(const QStringList &names);

    bool recovering() const { return recovery.timer.isActive(); }
    bool ready() const { return running() && !busy && !stopping && !version.isEmpty(); }
    bool working() const { return busy || stopping; }
    bool hasProxy() const { return systemProxy(); }
    bool hasTun() const { return tun; }
    bool supportsTun() const { return tunAvailable; }
    QString currentMode() const { return mode; }
    QString currentStatus() const { return status; }
    const QVariantList &selectorGroups() const { return groups; }
    quint64 session() const { return generation; }
    // Only uses temporary files, ephemeral loopback ports and a local HTTP origin.
    void fixtureProfiles();
    int checkCore();
    void parseGroups(const QJsonObject &all);
    bool running() const { return core.state() != QProcess::NotRunning; }

  private:
    // A single atomic index selects immutable YAML snapshots. Never expose URLs in card data.
    Q_PROPERTY(QVariantList profiles READ cards NOTIFY profilesChanged)
    Q_PROPERTY(QString profileName READ profileName NOTIFY profilesChanged)
    QJsonArray entries;
    QString active, target, incoming;
    QByteArray usage;
    bool indexError = false;
    int findEntry(const QString &id) const;
    QJsonObject entry(const QString &id) const;
    static QString uid();
    static QString snapshot(const QJsonObject &item);
    bool loadProfiles();
    bool commitIndex(const QJsonArray &items, const QString &selected);
    static void quota(QJsonObject &item, const QByteArray &header);
    bool commitValidated();
    QVariantList cards() const;
    QString profileName() const;
    void migrateProfiles(const QDir &legacy);

  public:
    int checkMigration();
    Q_INVOKABLE void importLegacy();
    QString subscription() const { return entry(active)["url"].toString(); }
    Q_INVOKABLE void quitApplication();
    void setBackgroundAvailable(bool available) {
        backgroundAvailable = available;
        emit changed();
    }
    void setWindowVisible(bool visible);
    Q_INVOKABLE void setSystemProxy(bool enable);
    Q_INVOKABLE void setIntervalMinutes(int minutes);
    Q_INVOKABLE void importLocal(const QUrl &url);
    Q_INVOKABLE void useProfile(QString id, bool download);
    Q_INVOKABLE void editProfile(QString id, QString name, bool remove);
    Controller();
    ~Controller() override;
    bool configured() const {
        auto file = snapshot(entry(active));
        return !file.isEmpty() && QFileInfo(dir.filePath(file)).isFile();
    }
    void initialize();
    Q_INVOKABLE void toggleTun(bool enabled);
    Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
    Q_INVOKABLE void restartForTun();
    Q_INVOKABLE void setLite(bool value);
    Q_INVOKABLE void setLogLevel(QString level);
    Q_INVOKABLE QString directory(QString key) const;
    Q_INVOKABLE void openDirectory(QString key);
    Q_INVOKABLE QVariantMap profileDetails(const QString &id) const;
    Q_INVOKABLE QVariantMap profileSource(const QString &id) const;
    Q_INVOKABLE QString runtimeYaml() const;
    Q_INVOKABLE QString diagnostics() const;
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE bool exportDiagnostics(const QUrl &url);
    Q_INVOKABLE bool backup(const QUrl &url, const QVariantMap &ui);
    Q_INVOKABLE QVariantMap restore(const QUrl &url);
    Q_INVOKABLE void setAutostart(bool enabled);
    Q_INVOKABLE void copyEnvironment(const QString &shell);
    Q_INVOKABLE void setPort(int port);
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void update(QString value);
    Q_INVOKABLE void loadRules();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void setMode(QString value);
    Q_INVOKABLE void choose(QString group, QString node);
  signals:
    void noticeChanged();
    void profilesChanged();
    void probeChanged();
    void rulesChanged();
    void statsChanged();
    void motionChanged();
    void changed();
};
