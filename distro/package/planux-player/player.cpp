#include "player.h"
#include "renderer.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QStandardPaths>
#include <cmath>
#include <mpv/client.h>

namespace {
QString localFile(const QUrl &url) {
    if (!url.isLocalFile() || !url.host().isEmpty()) return {};
    const QFileInfo file(url.toLocalFile());
    return file.isFile() && file.isReadable() ? file.absoluteFilePath() : QString();
}

QString resumeKey(const QString &path) {
    const QFileInfo file(path);
    const auto identity = path.toUtf8() + '\0' + QByteArray::number(file.size()) + ':'
                        + QByteArray::number(file.lastModified().toMSecsSinceEpoch());
    return "resume/" + QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex();
}

bool isSubtitle(const QString &path) {
    static const QStringList extensions{"srt", "ass", "ssa", "vtt", "sub"};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}
}

Player::Player(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    volume_ = qBound(0, settings_.value("volume", 80).toInt(), 100);
    handle_ = mpv_create();
    if (!handle_) { failed("无法创建播放引擎"); return; }
    for (const auto &option : QList<QPair<const char *, const char *>>{
             {"config", "no"}, {"load-scripts", "no"}, {"ytdl", "no"}, {"input-default-bindings", "no"},
             {"input-vo-keyboard", "no"}, {"osc", "no"}, {"terminal", "no"}, {"osd-level", "0"},
             {"access-references", "no"}, {"vo", "libmpv"}, {"hwdec", "auto-copy"}, {"sub-auto", "exact"},
             {"audio-file-auto", "no"}, {"idle", "yes"}, {"keep-open", "no"}})
        mpv_set_option_string(handle_, option.first, option.second);
#ifdef PLAYER_CHECK
    mpv_set_option_string(handle_, "ao", "null");
#endif
    mpv_set_option_string(handle_, "volume", QByteArray::number(volume_).constData());
    if (mpv_initialize(handle_) < 0) { failed("播放引擎初始化失败"); return; }
    renderer_ = std::make_unique<Renderer>(handle_);
    if (!renderer_->valid()) { failed("无法初始化视频输出"); return; }
    connect(renderer_.get(), &Renderer::available, this, [this] {
        auto frame = renderer_->take();
        if (!loaded_ && !loading_) return;
        image_ = std::move(frame);
        update();
    }, Qt::QueuedConnection);
    connect(renderer_.get(), &Renderer::failed, this, [this] { failed("画面渲染失败"); });
    connect(this, &QQuickItem::windowChanged, this, &Player::resizeVideo);
    connect(&checkpoint_, &QTimer::timeout, this, &Player::remember);
    checkpoint_.setInterval(5000);
    mpv_observe_property(handle_, 1, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle_, 2, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(handle_, 3, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(handle_, 4, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(handle_, 5, "track-list", MPV_FORMAT_NONE);
    mpv_set_wakeup_callback(handle_, [](void *data) {
        auto *player = static_cast<Player *>(data);
        if (!player->wakePending_.exchange(true))
            QMetaObject::invokeMethod(player, &Player::drain, Qt::QueuedConnection);
    }, this);
}

Player::~Player() {
    remember();
    if (handle_) {
        mpv_set_wakeup_callback(handle_, nullptr, nullptr);
        renderer_.reset();
        mpv_terminate_destroy(handle_);
    }
}

QUrl Player::folder() const {
    return QUrl::fromLocalFile(path().isEmpty() ?
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) : QFileInfo(path()).absolutePath());
}

void Player::resizeVideo() {
    if (!renderer_ || !window()) return;
    auto size = (QSizeF(width(), height()) * window()->effectiveDevicePixelRatio()).toSize();
    if (size.width() > 3840 || size.height() > 2160)
        size.scale(3840, 2160, Qt::KeepAspectRatio);
    renderer_->resize(size);
}

void Player::geometryChange(const QRectF &bounds, const QRectF &old) {
    QQuickItem::geometryChange(bounds, old);
    resizeVideo();
}

QSGNode *Player::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    if (image_.isNull() || !window()) { delete old; return nullptr; }
    auto *texture = window()->createTextureFromImage(image_, QQuickWindow::TextureIsOpaque);
    if (!texture) return old;
    auto *node = old ? static_cast<QSGSimpleTextureNode *>(old) : new QSGSimpleTextureNode;
    node->setTexture(texture);
    node->setOwnsTexture(true);
    node->setFiltering(QSGTexture::Linear);
    node->setRect(boundingRect());
    return node;
}

int Player::command(const QList<QByteArray> &arguments, quint64 token) {
    if (!handle_) return MPV_ERROR_UNINITIALIZED;
    QList<const char *> argv;
    for (const auto &arg : arguments) argv.append(arg.constData());
    argv.append(nullptr);
    return mpv_command_async(handle_, token, argv.data());
}

QString Player::propertyText(const char *name) const {
    char *value = mpv_get_property_string(handle_, name);
    const auto text = QString::fromUtf8(value);
    mpv_free(value);
    return text;
}

void Player::setPropertyText(const char *name, const QByteArray &value) {
    if (!handle_) return;
    const char *text = value.constData();
    mpv_set_property_async(handle_, 0, name, MPV_FORMAT_STRING, &text);
}

void Player::remember() {
    if (!loaded_ || duration_ < 60 || resumeKey_.isEmpty()) return;
    if (position_ >= 5 && position_ < duration_ - 10) settings_.setValue(resumeKey_, position_);
    else settings_.remove(resumeKey_);
}

void Player::reset() {
    checkpoint_.stop();
    loaded_ = loading_ = ended_ = buffering_ = paused_ = false;
    duration_ = position_ = 0;
    info_.clear();
    error_.clear();
    image_ = {};
    activeEntry_ = -1;
    audio_.clear();
    subs_.clear();
    audioId_ = subId_ = 0;
    update();
    emit tracksChanged();
    emit clockChanged();
}

void Player::failed(const QString &reason) {
    reset();
    error_ = reason;
    emit changed();
}

void Player::open(const QList<QUrl> &urls, bool append) {
    QStringList paths;
    for (const auto &url : urls) {
        const auto file = localFile(url);
        if (file.isEmpty()) continue;
        if (isSubtitle(file)) {
            if (urls.size() == 1) { addSubtitle(url); return; }
            continue;
        }
        if (!paths.contains(file) && (!append || !files_.contains(file))) paths << file;
    }
    if (paths.isEmpty()) { emit notice("没有可添加的本地视频"); return; }
    if (append && !files_.isEmpty()) {
        files_ += paths;
        emit queueChanged();
        return;
    }
    remember();
    files_ = paths;
    start(0, true);
}

void Player::start(int index, bool resume) {
    if (!renderer_ || !renderer_->valid() || index < 0 || index >= files_.size()) return;
    reset();
    index_ = index;
    loading_ = true;
    resume_ = resume;
    resumeKey_ = resumeKey(path());
    ++serial_;
    emit queueChanged();
    emit changed();
    setPropertyText("pause", "no");
    if (command({"loadfile", path().toUtf8(), "replace"}, serial_) < 0)
        failed("无法打开这个文件");
}

void Player::playAt(int index) {
    remember();
    start(index, index != index_);
}

void Player::step(int delta) {
    const int count = files_.size();
    if (count) playAt((index_ + delta + count) % count);
}

void Player::removeAt(int index) {
    if (index < 0 || index >= files_.size()) return;
    const bool current = index == index_;
    if (current) remember();
    files_.removeAt(index);
    if (files_.isEmpty()) {
        ++serial_;
        command({"stop"});
        reset();
        index_ = -1;
        emit changed();
    } else if (current) {
        start(qMin(index, int(files_.size()) - 1), true);
        return;
    } else if (index < index_) --index_;
    emit queueChanged();
}

void Player::toggle() {
    if (ended_ || !error_.isEmpty()) start(index_, false);
    else if (loaded_) command({"cycle", "pause"});
}

void Player::seek(double seconds) {
    if (!loaded_ || duration_ <= 0 || !std::isfinite(seconds)) return;
    const auto target = qBound(0., seconds, qMax(0., duration_ - .02));
    command({"seek", QByteArray::number(target, 'f', 3), "absolute+exact"});
}

void Player::frameStep() {
    if (loaded_) command({"frame-step"});
}

void Player::setVolume(int value) {
    volume_ = qBound(0, value, 100);
    settings_.setValue("volume", volume_);
    setPropertyText("volume", QByteArray::number(volume_));
    if (volume_ && muted_) setMuted(false);
    emit changed();
}

void Player::setMuted(bool value) {
    muted_ = value;
    setPropertyText("mute", value ? "yes" : "no");
    emit changed();
}

void Player::setSpeed(double value) {
    if (!std::isfinite(value)) return;
    speed_ = qBound(.25, value, 4.);
    setPropertyText("speed", QByteArray::number(speed_));
    emit changed();
}

void Player::setRepeatMode(int mode) {
    repeatMode_ = qBound(0, mode, 2);
    emit changed();
}

void Player::chooseTrack(bool subtitle, int id) {
    if (!loaded_) return;
    setPropertyText(subtitle ? "sid" : "aid", id ? QByteArray::number(id) : QByteArray("no"));
}

void Player::addSubtitle(const QUrl &url) {
    const auto file = localFile(url);
    if (!loaded_ || !isSubtitle(file)) { emit notice("请先播放视频，再选择本地字幕"); return; }
    command({"sub-add", file.toUtf8(), "select"});
}

void Player::refreshTracks() {
    mpv_node snapshot{};
    if (mpv_get_property(handle_, "track-list", MPV_FORMAT_NODE, &snapshot) < 0) return;
    audio_.clear();
    subs_.clear();
    audioId_ = subId_ = 0;
    const auto *tracks = snapshot.format == MPV_FORMAT_NODE_ARRAY ? snapshot.u.list : nullptr;
    for (int index = 0; tracks && index < tracks->num; ++index) {
        const auto &track = tracks->values[index];
        if (track.format != MPV_FORMAT_NODE_MAP) continue;
        const auto *fields = track.u.list;
        QString type, title, lang;
        int id = 0;
        bool selected = false;
        for (int field = 0; field < fields->num; ++field) {
            const auto key = QLatin1String(fields->keys[field]);
            const auto &value = fields->values[field];
            if (key == "id" && value.format == MPV_FORMAT_INT64) id = int(value.u.int64);
            if (key == "selected" && value.format == MPV_FORMAT_FLAG) selected = value.u.flag;
            if (value.format != MPV_FORMAT_STRING) continue;
            if (key == "type") type = QString::fromUtf8(value.u.string);
            if (key == "title") title = QString::fromUtf8(value.u.string);
            if (key == "lang") lang = QString::fromUtf8(value.u.string);
        }
        if (type != "audio" && type != "sub") continue;
        const bool audio = type == "audio";
        if (selected) (audio ? audioId_ : subId_) = id;
        if (title.isEmpty()) title = (audio ? "音轨 " : "字幕 ") + QString::number(id);
        if (!lang.isEmpty()) title += " · " + lang;
        (audio ? audio_ : subs_) << QVariantMap{{"id", id}, {"title", title}};
    }
    mpv_free_node_contents(&snapshot);
    emit tracksChanged();
}

void Player::drain() {
    wakePending_ = false;
    while (true) {
        auto *event = mpv_wait_event(handle_, 0);
        if (event->event_id == MPV_EVENT_NONE) break;
        switch (event->event_id) {
        case MPV_EVENT_START_FILE:
            activeEntry_ = static_cast<mpv_event_start_file *>(event->data)->playlist_entry_id;
            break;
        case MPV_EVENT_FILE_LOADED: {
            if (propertyText("path") != path()) break;
            loading_ = ended_ = false;
            loaded_ = true;
            duration_ = propertyText("duration").toDouble();
            refreshTracks();
            checkpoint_.start();
            const double from = settings_.value(resumeKey_, 0.).toDouble();
            if (resume_ && from >= 5 && from < duration_ - 10) {
                seek(from);
                emit notice("已从上次的位置继续播放");
            }
            emit changed();
            break;
        }
        case MPV_EVENT_VIDEO_RECONFIG: {
            const auto width = propertyText("width");
            const auto height = propertyText("height");
            if (!width.isEmpty() && !height.isEmpty()) {
                info_ = width + " × " + height + "   " + propertyText("video-format").toUpper();
                const auto hw = propertyText("hwdec-current");
                if (!hw.isEmpty() && hw != "no") info_ += " · " + hw;
                emit changed();
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *change = static_cast<mpv_event_property *>(event->data);
            if (event->reply_userdata == 5) {
                if (loaded_) refreshTracks();
                break;
            }
            if (!change->data || !loaded_) break;
            switch (event->reply_userdata) {
            case 1:
                position_ = *static_cast<double *>(change->data);
                emit clockChanged();
                continue;
            case 2: duration_ = *static_cast<double *>(change->data); break;
            case 3: paused_ = *static_cast<int *>(change->data); break;
            case 4: buffering_ = *static_cast<int *>(change->data); break;
            }
            emit changed();
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *end = static_cast<mpv_event_end_file *>(event->data);
            if (end->playlist_entry_id != activeEntry_ || index_ < 0) break;
            if (end->reason == MPV_END_FILE_REASON_ERROR) {
                failed("无法播放此视频：" + QString::fromUtf8(mpv_error_string(end->error)));
            } else if (end->reason == MPV_END_FILE_REASON_EOF && loaded_) {
                settings_.remove(resumeKey_);
                if (repeatMode_ == 1) start(index_, false);
                else if (index_ + 1 < files_.size()) start(index_ + 1, true);
                else if (repeatMode_ == 2) start(0, false);
                else {
                    checkpoint_.stop();
                    ended_ = true;
                    loaded_ = false;
                    position_ = duration_;
                    emit clockChanged();
                    emit changed();
                }
            }
            break;
        }
        case MPV_EVENT_COMMAND_REPLY:
            if (event->error < 0 && event->reply_userdata == serial_ && loading_) failed("视频加载失败");
            else if (event->error < 0 && !event->reply_userdata) emit notice("当前文件不支持此操作");
            break;
        default: break;
        }
    }
}
