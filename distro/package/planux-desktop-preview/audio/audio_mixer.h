#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <memory>

class AudioMixer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QStringList applications READ applications NOTIFY applicationsChanged)
    Q_PROPERTY(QVariantMap levels READ levels NOTIFY changed)
    Q_PROPERTY(QVariantList inputs READ inputs NOTIFY inputsChanged)
    Q_PROPERTY(QString defaultInput READ defaultInput NOTIFY changed)
    Q_PROPERTY(QString inputHint READ inputHint NOTIFY changed)

public:
    explicit AudioMixer(QObject *parent = nullptr);
    ~AudioMixer() override;
    bool active() const { return active_; }
    void setActive(bool active);
    bool ready() const { return ready_; }
    QString error() const { return error_; }
    QStringList applications() const { return levels_.keys(); }
    QVariantMap levels() const { return levels_; }
    QVariantList inputs() const { return inputs_; }
    QString defaultInput() const { return defaultInput_; }
    QString inputHint() const;
    Q_INVOKABLE void selectInput(const QString &key);
    Q_INVOKABLE void setVolume(const QString &key, int percent);
    Q_INVOKABLE void setMuted(const QString &key, bool muted);

signals:
    void activeChanged();
    void changed();
    void applicationsChanged();
    void inputsChanged();

private:
    struct Connection;
    void open();
    void close();
    void failed();
    void publish(QVariantMap levels, QVariantList inputs, QString selected);
    void write(const QString &key, int value, bool mute);
    std::unique_ptr<Connection> connection_;
    QTimer retry_;
    bool active_ = false, ready_ = false;
    QString error_, defaultInput_;
    QVariantList inputs_;
    QVariantMap levels_;
};
