#pragma once
#include <QJsonDocument>
#include <QObject>
#include <QProcess>
#include <QVariantMap>

class Printing final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
public:
    explicit Printing(QObject *parent = nullptr) : QObject(parent) {}
    bool busy() const { return pending; }
    QVariantMap state() const { return snapshot; }
    QString message() const { return feedback; }

    Q_INVOKABLE void request(const QString &operation, const QVariantMap &args) {
        if (pending) return;
        const QStringList actions{"start", "add", "remove", "default", "discover"};
        const bool admin = actions.contains(operation);
        if (!admin && operation != "list" && operation != "cancel" && operation != "drivers") return;
        pending = true;
        feedback.clear();
        auto *process = new QProcess(this);
        connect(process, &QProcess::errorOccurred, this, [this,process](auto error) {
            if (error == QProcess::FailedToStart)
                complete(process, tr("无法启动打印管理工具"));
        });
        connect(process, &QProcess::finished, this, [this,process,admin,operation](int code, auto status) {
            auto result = QJsonDocument::fromJson(process->readAllStandardOutput()).toVariant().toMap();
            if (status != QProcess::NormalExit || code || result.isEmpty()) {
                complete(process, admin ? tr("操作未完成，请检查管理员授权") : tr("打印管理工具未返回有效数据"));
                return;
            }
            const auto error = result.value("error").toString();
            if (error.isEmpty()) {
                if (operation == "discover" || operation == "drivers") {
                    snapshot["devices"] = result.value("devices");
                    snapshot["drivers"] = result.value("drivers");
                } else {
                    snapshot = result;
                }
            }
            complete(process, error.isEmpty() ? result.value("message").toString() : error);
        });
        process->start(admin ? "/usr/bin/planux-admin" : "/usr/libexec/planux-print",
                       admin ? QStringList{"printer-" + operation} : QStringList{operation});
        process->write(QJsonDocument::fromVariant(args).toJson(QJsonDocument::Compact) + "\n");
        process->closeWriteChannel();
        emit changed();
    }
signals:
    void changed();
private:
    void complete(QProcess *process, const QString &message) {
        process->deleteLater();
        feedback = message;
        pending = false;
        emit changed();
    }
    bool pending = false;
    QVariantMap snapshot;
    QString feedback;
};
