#pragma once
#include <QObject>
#include <QVariantList>

class VolumeCatalog;

// One lightweight handle per view. Discovery and operation serialization are
// process-wide. Only the initiating handle receives navigation and errors.
class StorageVolumes : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList volumes READ volumes NOTIFY volumesChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(QString busyVolume READ busyVolume NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool autoMount READ autoMount WRITE setAutoMount NOTIFY changed)
public:
    explicit StorageVolumes(QObject *parent = nullptr);
    QVariantList volumes() const;
    QString errorMessage() const;
    QString busyVolume() const;
    bool available() const;
    bool active() const { return active_; }
    void setActive(bool value);
    bool autoMount() const;
    void setAutoMount(bool value);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void openVolume(const QString &id);
    Q_INVOKABLE void ejectVolume(const QString &id);
    Q_INVOKABLE void checkNtfs(const QString &id);
    Q_INVOKABLE void repairNtfs(const QString &id);
    Q_INVOKABLE void dismissError();
signals:
    void changed();
    void volumesChanged();
    void activeChanged();
    void openRequested(const QString &mountPoint);
    void volumeUnavailable(const QString &mountPoint);
    void ntfsFinished(const QString &id, const QString &status);
private:
    friend class VolumeCatalog;
    VolumeCatalog *catalog_;
    QString error_;
    QString repairCandidate_;
    bool active_ = true;
};
