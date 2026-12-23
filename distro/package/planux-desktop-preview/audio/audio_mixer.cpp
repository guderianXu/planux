#include "audio_mixer.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>
#include <pulse/pulseaudio.h>

namespace {
struct Stream {
    uint32_t index;
    pa_cvolume volume;
    bool writable;
};

QString streamProperty(pa_proplist *props, const char *key)
{
    const char *s = pa_proplist_gets(props, key);
    return s ? QString::fromUtf8(s).simplified().left(256) : QString();
}

struct Lock {
    pa_threaded_mainloop *loop;
    explicit Lock(pa_threaded_mainloop *loop) : loop(loop) { pa_threaded_mainloop_lock(loop); }
    ~Lock() { pa_threaded_mainloop_unlock(loop); }
};
}

// The Pulse protocol covers native PulseAudio and PipeWire's Pulse bridge.
// Callbacks run on the Pulse thread. Only complete snapshots cross to Qt.
// Queued calls are scoped to this connection, including after a reconnect.
struct AudioMixer::Connection : QObject {
    AudioMixer *owner;
    pa_threaded_mainloop *loop = pa_threaded_mainloop_new();
    pa_context *context = nullptr;
    bool started = false, dirty = false;
    int outstanding = 0;
    QVariantMap levels;
    QVariantList inputs;
    QString selected;
    QMap<QString, QList<Stream>> pending, streams;
    QMap<QString, QByteArray> sources, nextSources;

    explicit Connection(AudioMixer *mixer) : owner(mixer) {}
    ~Connection() override
    {
        if (started) pa_threaded_mainloop_stop(loop);
        if (context) {
            pa_context_set_state_callback(context, nullptr, nullptr);
            pa_context_disconnect(context);
            pa_context_unref(context);
        }
        if (loop) pa_threaded_mainloop_free(loop);
    }

    void fail()
    {
        QMetaObject::invokeMethod(this, [this] { owner->failed(); }, Qt::QueuedConnection);
    }

    bool start()
    {
        if (!loop) return false;
        context = pa_context_new(pa_threaded_mainloop_get_api(loop), "Planux Sound Settings");
        if (!context) return false;
        pa_context_set_state_callback(context, [](pa_context *c, void *data) {
            auto self = static_cast<Connection *>(data);
            switch (pa_context_get_state(c)) {
            case PA_CONTEXT_READY:
                pa_context_set_subscribe_callback(c, [](pa_context *, pa_subscription_event_type_t,
                                                       uint32_t, void *data) {
                    static_cast<Connection *>(data)->refresh();
                }, self);
                self->watch(pa_context_subscribe(c, pa_subscription_mask_t(PA_SUBSCRIPTION_MASK_SERVER |
                    PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SINK_INPUT), subscribed, self));
                break;
            case PA_CONTEXT_FAILED:
            case PA_CONTEXT_TERMINATED:
                self->fail();
                break;
            default: break;
            }
        }, this);
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) return false;
        started = pa_threaded_mainloop_start(loop) == 0;
        return started;
    }

    static void subscribed(pa_context *, int ok, void *data)
    {
        auto self = static_cast<Connection *>(data);
        if (ok) self->refresh();
        else self->fail();
    }

    void watch(pa_operation *op)
    {
        if (op) pa_operation_unref(op);
        else fail();
    }

    void refresh()
    {
        if (outstanding) { dirty = true; return; }
        outstanding = 3;
        levels.clear();
        pending.clear();
        inputs.clear();
        nextSources.clear();
        selected.clear();
        watch(pa_context_get_server_info(context, [](pa_context *, const pa_server_info *info, void *data) {
            auto self = static_cast<Connection *>(data);
            if (!info) return self->fail();
            self->selected = QString::fromUtf8(info->default_source_name);
            self->complete();
        }, this));
        watch(pa_context_get_source_info_list(context, source, this));
        watch(pa_context_get_sink_input_info_list(context, playback, this));
    }

    static void source(pa_context *, const pa_source_info *i, int end, void *data)
    {
        auto self = static_cast<Connection *>(data);
        if (end < 0) return self->fail();
        if (end) return self->complete();
        if (!i->name || i->monitor_of_sink != PA_INVALID_INDEX) return;
        const QString id = QString::fromUtf8(i->name);
        const QString key = QString::number(i->index) + ":" + id;
        self->nextSources.insert(key, i->name);
        self->inputs.append(QVariantMap{{"key", key}, {"id", id},
            {"name", QString::fromUtf8(i->description ? i->description : i->name)}});
    }

    static void playback(pa_context *, const pa_sink_input_info *i, int end, void *data)
    {
        auto self = static_cast<Connection *>(data);
        if (end < 0) return self->fail();
        if (end) return self->complete();
        if (i->corked) return;
        const auto appId = streamProperty(i->proplist, PA_PROP_APPLICATION_ID);
        const auto binary = streamProperty(i->proplist, PA_PROP_APPLICATION_PROCESS_BINARY);
        auto name = streamProperty(i->proplist, PA_PROP_APPLICATION_NAME);
        if (name.isEmpty()) name = !binary.isEmpty() ? binary : appId;
        if (name.isEmpty()) name = QStringLiteral("播放流 %1").arg(i->index);
        const QString key = !appId.isEmpty() ? "id:" + appId :
            !binary.isEmpty() ? "bin:" + binary + "/" + name : "name:" + name;
        const bool valid = i->has_volume && pa_cvolume_valid(&i->volume);
        const int percent = valid ? qRound(pa_cvolume_max(&i->volume) * 100.0 / PA_VOLUME_NORM) : 0;
        auto row = self->levels.value(key).toMap();
        row["name"] = name;
        row["volume"] = qMax(row.value("volume").toInt(), percent);
        row["muted"] = row.value("muted", true).toBool() && i->mute;
        row["writable"] = row.value("writable", true).toBool() && valid && i->volume_writable;
        auto &group = self->pending[key];
        group.append(Stream{i->index, i->volume, valid && bool(i->volume_writable)});
        row["count"] = group.size();
        self->levels.insert(key, row);
    }

    void complete()
    {
        if (--outstanding) return;
        streams = pending;
        sources = nextSources;
        QMetaObject::invokeMethod(this, [this, l = levels, in = inputs, s = selected] {
            owner->publish(l, in, s);
        }, Qt::QueuedConnection);
        if (dirty) { dirty = false; refresh(); }
    }

    static void written(pa_context *, int ok, void *data)
    {
        auto self = static_cast<Connection *>(data);
        QMetaObject::invokeMethod(self, [self, ok] {
            self->owner->error_ = ok ? QString() : QStringLiteral("声音设置未生效，请检查设备或应用是否仍可用。");
            emit self->owner->changed();
        }, Qt::QueuedConnection);
        self->refresh();
    }
};

AudioMixer::AudioMixer(QObject *parent) : QObject(parent)
{
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &AudioMixer::open);
}

AudioMixer::~AudioMixer() { connection_.reset(); }

QString AudioMixer::inputHint() const
{
    if (!ready_) return {};
    if (!inputs_.isEmpty()) return QStringLiteral("选择默认麦克风。通话中的应用可能需要重新选择输入。");
    const QDir sound("/dev/snd");
    const auto devices = sound.entryInfoList({"pcmC*D*c"}, QDir::System | QDir::Files);
    for (const auto &device : devices)
        if (device.isReadable() && device.isWritable()) return QStringLiteral("声音服务未提供可用输入，请检查设备连接和录音配置。");
    return devices.isEmpty() ? QStringLiteral("没有可用的输入设备，请连接麦克风。")
                             : QStringLiteral("当前账户无权访问录音设备，请检查 audio 组权限并重新登录。");
}

void AudioMixer::setActive(bool active)
{
    if (active_ == active) return;
    active_ = active;
    if (active) open();
    else close();
    emit activeChanged();
}

void AudioMixer::open()
{
    connection_ = std::make_unique<Connection>(this);
    if (!connection_->start()) failed();
}

void AudioMixer::close()
{
    retry_.stop();
    connection_.reset();
    ready_ = false;
    error_.clear();
    levels_.clear();
    inputs_.clear();
    defaultInput_.clear();
    emit applicationsChanged();
    emit inputsChanged();
    emit changed();
}

void AudioMixer::failed()
{
    close();
    error_ = QStringLiteral("无法连接声音服务，正在重试…");
    if (active_) retry_.start(2500);
    emit changed();
}

void AudioMixer::publish(QVariantMap levels, QVariantList inputs, QString selected)
{
    const bool appsChanged = levels.keys() != levels_.keys();
    const bool devicesChanged = inputs != inputs_;
    levels_ = std::move(levels);
    inputs_ = std::move(inputs);
    defaultInput_ = std::move(selected);
    if (!ready_) error_.clear();
    ready_ = true;
    if (appsChanged) emit applicationsChanged();
    if (devicesChanged) emit inputsChanged();
    emit changed();
}

void AudioMixer::selectInput(const QString &key)
{
    if (!ready_) return;
    auto &c = *connection_;
    Lock guard(c.loop);
    const auto name = c.sources.value(key);
    if (!name.isEmpty())
        c.watch(pa_context_set_default_source(c.context, name.constData(), Connection::written, &c));
}

void AudioMixer::setVolume(const QString &key, int percent) { write(key, qBound(0, percent, 100), false); }
void AudioMixer::setMuted(const QString &key, bool muted) { write(key, muted, true); }

void AudioMixer::write(const QString &key, int value, bool mute)
{
    if (!ready_ || !levels_.contains(key)) return;
    auto &c = *connection_;
    Lock guard(c.loop);
    for (const auto &stream : c.streams.value(key)) {
        if (mute) {
            c.watch(pa_context_set_sink_input_mute(c.context, stream.index, value, Connection::written, &c));
        } else if (stream.writable) {
            auto volume = stream.volume;
            pa_cvolume_scale(&volume, qRound(value * PA_VOLUME_NORM / 100.0));
            c.watch(pa_context_set_sink_input_volume(c.context, stream.index, &volume, Connection::written, &c));
        }
    }
}
