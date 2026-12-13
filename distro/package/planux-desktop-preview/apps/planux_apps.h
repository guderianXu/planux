#pragma once

#include <QObject>
#include <QVariant>
#include <QUrl>
#include <atomic>
#include <memory>

class FileJob final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QVariantMap result READ result NOTIFY changed)
public:
    using Stop = std::shared_ptr<std::atomic_bool>;
    explicit FileJob(QObject *parent) : QObject(parent) {}
    ~FileJob() override { cancel(); }
    bool busy() const { return bool(stop_); }
    QVariantMap result() const { return result_; }
    Q_INVOKABLE void start(const QString &task, const QStringList &paths, const QString &name, bool hidden);
    Q_INVOKABLE void cancel() { if (stop_) *stop_ = true; }
    static QVariantMap run(const QString &task, const QStringList &paths, const QString &name,
                           bool hidden, const Stop &stop);
signals:
    void changed();
    void finished();
private:
    Stop stop_;
    QVariantMap result_;
};

class PlanuxApps final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString homeSpace READ homeSpace NOTIFY volumesChanged)
    Q_PROPERTY(QVariantList volumes READ volumes NOTIFY volumesChanged)
public:
    Q_CLASSINFO("D-Bus Interface", "org.planux.ImageViewer1")
    explicit PlanuxApps(QObject *parent=nullptr);
    Q_SCRIPTABLE Q_INVOKABLE bool OpenImage(const QString &path);
    QString homeSpace() const { return homeSpace_; }
    QVariantList volumes() const { return volumes_; }
    Q_INVOKABLE void refreshVolumes();
    // Empty input opens the overview. Explicit paths start a scoped analysis.
    Q_INVOKABLE void openCleaner(const QString &path);
    Q_INVOKABLE QObject *createBrowser(QObject *owner);
    Q_INVOKABLE QObject *createViewer(QObject *owner);
    Q_INVOKABLE QObject *createJob(QObject *owner) { return new FileJob(owner); }
    Q_INVOKABLE QUrl fileUrl(const QString &path) const { return QUrl::fromLocalFile(path); }
    Q_INVOKABLE QString localPath(const QUrl &url) const {
        return url.isLocalFile() && url.host().isEmpty() ? url.toLocalFile() : QString();
    }
    Q_INVOKABLE void showImage(const QString &path) { emit imageRequested(path); }
signals:
    void imageRequested(const QString &path);
    void volumesChanged();
private:
    QString homeSpace_ = QStringLiteral("正在读取…");
    QVariantList volumes_;
    bool refreshing_ = false;
};
