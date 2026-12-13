#pragma once

#include <QImage>
#include <QQuickItem>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <atomic>
#include <memory>

struct mpv_handle;
class Renderer;

class Player : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QStringList files READ files NOTIFY queueChanged)
    Q_PROPERTY(QString path READ path NOTIFY queueChanged)
    Q_PROPERTY(int index READ index NOTIFY queueChanged)
    Q_PROPERTY(double position READ position NOTIFY clockChanged)
    Q_PROPERTY(double duration READ duration NOTIFY changed)
    Q_PROPERTY(bool paused READ paused NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool ended READ ended NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString info READ info NOTIFY changed)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY changed)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY changed)
    Q_PROPERTY(double speed READ speed WRITE setSpeed NOTIFY changed)
    Q_PROPERTY(int repeatMode READ repeatMode WRITE setRepeatMode NOTIFY changed)
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList subtitles READ subtitles NOTIFY tracksChanged)
    Q_PROPERTY(int audioId READ audioId NOTIFY tracksChanged)
    Q_PROPERTY(int subtitleId READ subtitleId NOTIFY tracksChanged)
    Q_PROPERTY(QUrl folder READ folder NOTIFY queueChanged)
public:
    explicit Player(QQuickItem *parent = nullptr);
    ~Player() override;
    QStringList files() const { return files_; }
    QString path() const { return files_.value(index_); }
    int index() const { return index_; }
    double position() const { return position_; }
    double duration() const { return duration_; }
    bool paused() const { return paused_; }
    bool loading() const { return loading_ || buffering_; }
    bool ready() const { return loaded_; }
    bool ended() const { return ended_; }
    QString error() const { return error_; }
    QString info() const { return info_; }
    int volume() const { return volume_; }
    bool muted() const { return muted_; }
    double speed() const { return speed_; }
    int repeatMode() const { return repeatMode_; }
    QVariantList audioTracks() const { return audio_; }
    QVariantList subtitles() const { return subs_; }
    int audioId() const { return audioId_; }
    int subtitleId() const { return subId_; }
    QUrl folder() const;
    void setVolume(int value);
    void setMuted(bool value);
    void setSpeed(double value);
    void setRepeatMode(int mode);
    Q_INVOKABLE void open(const QList<QUrl> &urls, bool append);
    Q_INVOKABLE void playAt(int index);
    Q_INVOKABLE void step(int delta);
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void seek(double seconds);
    Q_INVOKABLE void frameStep();
    Q_INVOKABLE void chooseTrack(bool subtitle, int id);
    Q_INVOKABLE void addSubtitle(const QUrl &url);
    Q_INVOKABLE void removeAt(int index);
signals:
    void changed();
    void queueChanged();
    void tracksChanged();
    void clockChanged();
    void notice(QString text);
protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &bounds, const QRectF &old) override;
private:
    void drain();
    void resizeVideo();
    void remember();
    void start(int index, bool resume);
    void refreshTracks();
    void failed(const QString &reason);
    void reset();
    int command(const QList<QByteArray> &arguments, quint64 token = 0);
    QString propertyText(const char *name) const;
    void setPropertyText(const char *name, const QByteArray &value);

    mpv_handle *handle_ = nullptr;
    std::unique_ptr<Renderer> renderer_;
    std::atomic_bool wakePending_{false};
    QImage image_;
    QStringList files_;
    int index_ = -1, volume_ = 80, repeatMode_ = 0, audioId_ = 0, subId_ = 0;
    double duration_ = 0, position_ = 0, speed_ = 1;
    bool paused_ = false, muted_ = false, loading_ = false, loaded_ = false;
    bool ended_ = false, buffering_ = false, resume_ = false;
    QString info_, error_, resumeKey_;
    QVariantList audio_, subs_;
    quint64 serial_ = 0;
    qint64 activeEntry_ = -1;
    QSettings settings_;
    QTimer checkpoint_;
};
