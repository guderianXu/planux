#include "image_session.h"
#include "gis_raster.h"
#include <QCache>
#include <QClipboard>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingReply>
#include <QUuid>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QMutex>
#include <QPromise>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QThreadPool>

namespace {
const auto portal = QStringLiteral("org.freedesktop.portal.Desktop");
const auto requestInterface = QStringLiteral("org.freedesktop.portal.Request");
using Pattern = QPair<uint, QString>;
using Filter = QPair<QString, QList<Pattern>>;

class Provider final : public QQuickImageProvider {
public:
    Provider() : QQuickImageProvider(Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        QImage result;
        if (id == "checker") {
            result = QImage(24, 24, QImage::Format_RGB32);
            for (int row = 0; row < 24; ++row)
                for (int col = 0; col < 24; ++col)
                    result.setPixel(col, row, (row < 12) == (col < 12) ? 0xff434852 : 0xff363b44);
        } else if (id.startsWith("thumb/")) {
            const auto path = QUrl::fromPercentEncoding(id.mid(6).toUtf8());
            result = Picture::read(path, 160, 1, {}, std::make_shared<Picture::Meter>()).image;
        } else {
            QMutexLocker lock(&mutex);
            result = frames.value(id);
        }
        if (size) *size = result.size();
        return result;
    }
    QUrl publish(QUrl old, const QImage &image) {
        QMutexLocker lock(&mutex);
        frames.remove(old.path().mid(1));
        if (image.isNull()) return {};
        const auto id = QString::number(++serial);
        frames.insert(id, image);
        return QUrl("image://planuxpreview/" + id);
    }
private:
    quint64 serial = 0;
    QMutex mutex;
    QHash<QString, QImage> frames;
};

QThreadPool *pool(bool speculative) {
    static QThreadPool foreground, preload;
    static const bool configured = [] {
        foreground.setMaxThreadCount(2);
        preload.setMaxThreadCount(1);
        return true;
    }();
    Q_UNUSED(configured)
    return speculative ? &preload : &foreground;
}

template<class Work, class Done>
void enqueue(QObject *owner, Picture::Progress meter, Work work, Done done) {
    using Result = decltype(work());
    auto *watch = new QFutureWatcher<Result>(owner);
    QObject::connect(watch, &QFutureWatcher<Result>::finished, owner, [watch, meter, done] {
        watch->deleteLater();
        if (!meter->stop) done(watch->result());
    });
    auto promise = std::make_shared<QPromise<Result>>();
    watch->setFuture(promise->future());
    pool(false)->start([meter, work, promise] {
        promise->start();
        if (!meter->stop) promise->addResult(work());
        promise->finish();
    });
}

QString keyFor(const QString &path, int edge, int page) {
    const QFileInfo info(path);
    return QString("%1:%2:%3:%4:").arg(edge).arg(page).arg(info.size())
        .arg(info.lastModified().toMSecsSinceEpoch()) + path;
}

QSize editedSize(QSize size, const QVariantList &edits) {
    for (const auto &item : edits) {
        const auto op = item.toMap();
        if (op["kind"] == "rotate") size.transpose();
        if (op["kind"] == "crop") {
            QRectF rect(op["x"].toDouble() * size.width(), op["y"].toDouble() * size.height(),
                        op["w"].toDouble() * size.width(), op["h"].toDouble() * size.height());
            size = rect.normalized().toAlignedRect().intersected(QRect(QPoint(), size)).size();
        }
    }
    return size;
}
}

struct ImageSession::Store {
    Provider *provider = nullptr;
    QMutex mutex;
    QCache<QString, Picture::Frame> cache{96 * 1024};
    Picture::Frame get(const QString &key) {
        QMutexLocker lock(&mutex);
        auto *entry = cache.object(key);
        return entry ? *entry : Picture::Frame{};
    }
    void put(const QString &key, const Picture::Frame &frame) {
        if (frame.image.isNull() || frame.bytes() > (48 << 20)) return;
        QMutexLocker lock(&mutex);
        cache.insert(key, new Picture::Frame(frame), 1 + frame.bytes() / 1024);
    }
    void clear() {
        QMutexLocker lock(&mutex);
        cache.clear();
    }
};

ImageSession::ImageSession(QObject *owner) : QObject(owner), store_(std::make_shared<Store>()) {
    auto *engine = qmlEngine(owner);
    if (engine) {
        auto *provider = static_cast<Provider *>(engine->imageProvider("planuxpreview"));
        if (!provider) {
            provider = new Provider;
            engine->addImageProvider("planuxpreview", provider);
        }
        store_->provider = provider;
    }
    timer_.setInterval(60);
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (!active_) return;
        const int value = active_->percent;
        if (progress_ != value) {
            progress_ = value;
            emit progressChanged();
        }
    });
    animation_.setSingleShot(true);
    connect(&animation_, &QTimer::timeout, this, [this] {
        if (animated()) showFrame((index_ + 1) % original_.animation.size());
    });
}

ImageSession::~ImageSession() {
    if (active_) active_->stop = true;
    if (warming_) warming_->stop = true;
    if (detailWork_) detailWork_->stop = true;
}

bool ImageSession::listen(const QString &handle) {
    auto bus = QDBusConnection::sessionBus();
    if (!request_.isEmpty())
        bus.disconnect(portal, request_, requestInterface, "Response", this, SLOT(chooserResponse(uint,QVariantMap)));
    request_ = handle;
    if (!handle.isEmpty() && !bus.connect(portal, handle, requestInterface, "Response",
                                          this, SLOT(chooserResponse(uint,QVariantMap)))) {
        request_.clear();
        emit notice("无法连接访达文件选择器");
    }
    emit changed();
    return !request_.isEmpty();
}

void ImageSession::dismissChooser() {
    if (!choosing()) return;
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(portal, request_, requestInterface, "Close"));
    listen({});
}

bool ImageSession::choose(const QString &mode, const QString &path, const QString &format) {
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected() || (!qgetenv("PLANUX_DESKTOP").startsWith("plaos")
        && !qgetenv("XDG_CURRENT_DESKTOP").toLower().contains("macoslinux"))) return false;
    if (choosing()) return true;
    const bool save = mode == "save", folder = mode == "folder";
    mode_ = mode;
    const auto token = "planux" + QUuid::createUuid().toString(QUuid::Id128);
    const auto predicted = "/org/freedesktop/portal/desktop/request/" +
        bus.baseService().mid(1).replace('.', '_') + "/" + token;
    if (!listen(predicted)) return true;
    QVariantMap options{{"handle_token", token}, {"modal", true}};
    auto directory = path.isEmpty() ? QDir::homePath() : QFileInfo(path).absolutePath();
    options["current_folder"] = QFile::encodeName(directory) + '\0';
    if (!save) {
        options["multiple"] = !folder;
        options["directory"] = folder;
    } else options["current_name"] = (path.isEmpty() ? QString("剪贴板") : QFileInfo(path).completeBaseName()) + "-导出." + format;
    if (!folder) {
        qDBusRegisterMetaType<Pattern>();
        qDBusRegisterMetaType<QList<Pattern>>();
        qDBusRegisterMetaType<Filter>();
        qDBusRegisterMetaType<QList<Filter>>();
        QList<Pattern> patterns;
        const QStringList extensions = save ? QStringList{format} :
            QStringList{"png", "jpeg", "jpg", "webp", "gif", "bmp", "ico", "svg", "pdf", "tif", "tiff", "btf"};
        for (const auto &extension : extensions)
            patterns << Pattern{0, "*." + extension} << Pattern{0, "*." + extension.toUpper()};
        QList<Filter> filters{{save ? format.toUpper() : QString("图片和 PDF"), patterns}};
        if (!save) filters << Filter{"所有文件", {{0, "*"}}};
        options["filters"] = QVariant::fromValue(filters);
    }
    auto call = QDBusMessage::createMethodCall(portal, "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser", save ? "SaveFile" : "OpenFile");
    call << QString() << QString(save ? "导出图片" : folder ? "选择批量导出位置" : "打开图片或 PDF") << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 5000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, predicted] {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (request_ != predicted) return;
        if (reply.isError()) {
            listen({});
            emit notice("访达选择器未响应：" + reply.error().message());
        } else if (reply.value().path() != predicted) listen(reply.value().path());
    });
    return true;
}

void ImageSession::chooserResponse(uint response, const QVariantMap &results) {
    if (!choosing()) return;
    listen({});
    if (response != 0) {
        if (response != 1) emit notice("文件选择请求失败");
        return;
    }
    QStringList paths;
    for (const auto &uri : results.value("uris").toStringList()) {
        const QUrl url(uri);
        if (url.isLocalFile() && url.host().isEmpty() && QDir::isAbsolutePath(url.toLocalFile()))
            paths << url.toLocalFile();
    }
    if (paths.isEmpty()) emit notice("请选择本地文件");
    else emit chosen(mode_, paths);
}

void ImageSession::stopDetail() {
    if (detailWork_) detailWork_->stop = true;
    detailWork_.reset();
    if (!detail_.isEmpty()) detail_ = store_->provider->publish(detail_, {});
    detailPixels_ = {};
    region_ = {};
}

void ImageSession::finish() {
    timer_.stop();
    active_.reset();
    progress_ = -1;
    task_.clear();
    emit progressChanged();
}

void ImageSession::cancel() {
    if (active_) active_->stop = true;
    if (warming_) warming_->stop = true;
    stopDetail();
    finish();
    emit changed();
}

void ImageSession::reset() {
    animation_.stop();
    path_.clear();
    key_.clear();
    original_ = {};
    displayed_ = {};
    edits_.clear();
    size_ = {};
    if (!source_.isEmpty()) source_ = store_->provider->publish(source_, {});
    cancel();
}

Picture::Progress ImageSession::begin(const QString &name) {
    if (active_) active_->stop = true;
    animation_.stop();
    stopDetail();
    task_ = name;
    progress_ = -1;
    active_ = std::make_shared<Picture::Meter>();
    timer_.start();
    emit progressChanged();
    emit changed();
    return active_;
}

void ImageSession::display(const QImage &image) {
    displayed_ = image;
    if (store_->provider) source_ = store_->provider->publish(source_, image);
    emit changed();
}

void ImageSession::showFrame(int index) {
    index_ = index;
    animation_.start(original_.delays.at(index));
    display(original_.animation.at(index));
}

void ImageSession::toggleAnimation() {
    if (!animated() || active_ || !edits_.isEmpty()) return;
    if (playing()) {
        animation_.stop();
        emit changed();
    } else showFrame(index_);
}

void ImageSession::accept(Picture::Frame frame) {
    finish();
    if (frame.image.isNull()) {
        emit changed();
        emit failed(frame.error.isEmpty() ? "无法显示文件" : frame.error);
        return;
    }
    original_ = std::move(frame);
    size_ = original_.size;
    if (animated()) showFrame(0);
    else display(original_.image);
    if (original_.info.contains("动画")) emit notice(original_.info["动画"].toString());
}

void ImageSession::load(const QString &path, int edge, int page) {
    loadBand(path, edge, page, 0);
}

void ImageSession::selectBand(int band) {
    if (active_ || !bands() || band < 0 || band > bands() || band == selectedBand()) return;
    loadBand(path_, edge_, 1, band);
}

void ImageSession::changePyramid(bool remove) {
    if (active_ || !bands() || hasPyramid() != remove) return;
    auto meter = begin(remove ? "清理本地金字塔" : "生成本地金字塔");
    enqueue(this, meter, [path = path_, meter, remove]() -> QString {
        if (!remove) return Picture::buildPyramid(path, meter);
        return Picture::removePyramid(path) ? QString() : QString("无法清理本地缓存");
    }, [this, remove](const QString &error) {
        finish();
        emit changed();
        if (!error.isEmpty()) { emit notice(error); return; }
        store_->clear();
        loadBand(path_, edge_, 1, selectedBand());
        emit notice(remove ? "金字塔缓存已清理" : "本地金字塔已生成，原文件未改动");
    });
}

void ImageSession::loadBand(QString path, int edge, int page, int band) {
    if (path != path_ || !bands()) reset();
    if (path.isEmpty()) return;
    path_ = path;
    page_ = qMax(1, page);
    edge_ = qBound(1280, edge, 3072);
    const auto store = store_;
    const int pixels = edge_, number = page_;
    auto meter = begin("正在载入");
    enqueue(this, meter, [store, path, pixels, number, band, meter] {
        const auto key = keyFor(path, pixels, number);
        const bool raster = Picture::isRaster(path);
        const auto cacheKey = raster ? key + Picture::rasterKey(path) + ":" + QString::number(band) : key;
        auto result = store->get(cacheKey);
        if (result.image.isNull()) {
            Picture::RasterStyle style;
            style.selected = band;
            result = raster ? Picture::readRaster(path, pixels, {}, meter, style)
                            : Picture::read(path, pixels, number, {}, meter);
            if (!meter->stop) store->put(cacheKey, result);
        }
        return qMakePair(key, result);
    }, [this](auto output) {
        if (bands() && output.second.image.isNull()) {
            finish();
            emit changed();
            emit notice(output.second.error);
            return;
        }
        key_ = output.first;
        accept(std::move(output.second));
    });
}

void ImageSession::preload(const QStringList &paths) {
    if (warming_) warming_->stop = true;
    if (paths.isEmpty() || !edge_) return;
    warming_ = std::make_shared<Picture::Meter>();
    const auto store = store_;
    pool(true)->start([store, paths, pixels = edge_, meter = warming_] {
        for (const auto &path : paths.mid(0, 2)) {
            if (meter->stop) return;
            if (Picture::isRaster(path)) continue;
            const auto key = keyFor(path, pixels, 1);
            if (!store->get(key).image.isNull()) continue;
            auto result = Picture::read(path, pixels, 1, {}, meter);
            if (!meter->stop) store->put(key, result);
        }
    });
}

bool ImageSession::canDetail() const {
    return !active_ && !animated() && edits_.isEmpty() && original_.info["可分区"].toBool()
        && original_.size != original_.image.size();
}

void ImageSession::zoomRegion(QRectF area, int edge) {
    if (!canDetail()) return;
    const QRect rect = area.toAlignedRect().intersected(QRect(QPoint(), size_));
    if (rect.isEmpty() && !detailWork_ && detail_.isEmpty()) return;
    stopDetail();
    if (rect.isEmpty()) { emit changed(); return; }
    detailWork_ = std::make_shared<Picture::Meter>();
    emit changed();
    enqueue(this, detailWork_, [path = path_, rect, edge, style = original_.raster, meter = detailWork_,
                                key = key_, pixels = edge_, store = store_] {
        if (!style.bands) return Picture::read(path, qBound(512, edge, 4096), 1, rect, meter);
        if (keyFor(path, pixels, 1) != key) {
            Picture::Frame error;
            error.error = "源影像已变更，请重新打开";
            return error;
        }
        const auto id = key + Picture::rasterKey(path) + QString(":window:%1:%2:%3:%4:%5:%6")
            .arg(style.selected).arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()).arg(edge);
        auto result = store->get(id);
        if (result.image.isNull()) {
            result = Picture::readRaster(path, qMax(edge, 512), rect, meter, style);
            if (!meter->stop) store->put(id, result);
        }
        return result;
    }, [this, rect](const Picture::Frame &result) {
        detailWork_.reset();
        if (result.image.isNull() || !store_->provider) {
            emit changed();
            if (!result.error.isEmpty()) emit notice(result.error);
            return;
        }
        region_ = rect;
        sparseDetail_ = result.raster.sparse;
        if (bands()) detailPixels_ = result.image;
        detail_ = store_->provider->publish(detail_, result.image);
        emit changed();
    });
}

void ImageSession::paste() {
    const auto image = QGuiApplication::clipboard()->image();
    if (image.isNull()) { emit notice("剪贴板中没有图片"); return; }
    reset();
    Picture::Frame frame;
    frame.image = image;
    frame.size = image.size();
    frame.info["文件"] = "剪贴板";
    accept(frame);
    emit pasted();
}

void ImageSession::copy() {
    if (bands() && (sparse() || readingDetail())) { emit notice("请先放大并等影像区域加载完成"); return; }
    if (!detailPixels_.isNull()) {
        QGuiApplication::clipboard()->setImage(detailPixels_);
        emit notice("已复制当前影像窗口，不含地理配准");
        return;
    }
    if (!displayed_.isNull()) {
        QGuiApplication::clipboard()->setImage(displayed_);
        emit notice(displayed_.size() == size_ ? "图片已复制" : "已复制当前预览分辨率的图片");
    }
}

void ImageSession::render(const QVariantList &edits) {
    if (original_.image.isNull() || bands()) return;
    auto meter = begin("应用编辑");
    enqueue(this, meter, [image = original_.image, edits] { return Picture::apply(image, edits); },
        [this, edits](const QImage &image) {
            finish();
            edits_ = edits;
            size_ = editedSize(original_.size, edits);
            display(image);
        });
}

void ImageSession::ocr() {
    if (active_ || displayed_.isNull()) return;
    if (bands() && (sparse() || readingDetail())) { emit notice("请先放大并等影像区域加载完成"); return; }
    const auto image = detailPixels_.isNull() ? displayed_ : detailPixels_;
    auto meter = begin("正在识别中英文");
    enqueue(this, meter, [image, meter] {
        QString error;
        const auto text = Picture::recognize(image, meter, error);
        return qMakePair(text, error);
    }, [this](const auto &result) {
        finish();
        emit changed();
        if (!result.second.isEmpty()) emit notice(result.second);
        else emit recognized(result.first);
    });
}

void ImageSession::exportTo(const QString &target, int edge, int quality, bool replace) {
    if (active_ || displayed_.isNull()) return;
    auto meter = begin("正在导出");
    enqueue(this, meter, [path = path_, key = key_, pixels = edge_, page = page_, original = original_,
                          edits = edits_, meter, edge, target, quality, replace]() -> QString {
        if (path == target && (original.animation.size() > 1 || original.pages > 1)) return "动态图片和 PDF 请另存为";
        if (!path.isEmpty() && keyFor(path, pixels, page) != key) return "源文件已变化，请重新打开";
        if (original.raster.bands) {
            if (path == target) return "GIS 源文件只读";
            const auto frame = Picture::readRaster(path, edge > 0 ? edge : 3072, {}, meter, original.raster, true);
            if (frame.image.isNull()) return frame.error;
            if (meter->stop) return {};
            return Picture::save(frame.image, target, quality, replace);
        }
        auto image = original.image;
        if (original.size != image.size() && (edge <= 0 || edge > qMax(image.width(), image.height()) || !edits.isEmpty())) {
            const auto finalSize = editedSize(original.size, edits);
            const int fullEdge = qMax(original.size.width(), original.size.height());
            const int editedEdge = qMax(1, qMax(finalSize.width(), finalSize.height()));
            const int requested = edge > 0 && edge < editedEdge
                ? int((qint64(fullEdge) * edge + editedEdge - 1) / editedEdge) : fullEdge;
            auto full = Picture::read(path, requested, page, {}, meter);
            if (full.image.isNull()) return full.error;
            image = full.image;
        }
        image = Picture::apply(image, edits);
        if (edge > 0 && qMax(image.width(), image.height()) > edge)
            image = image.scaled(edge, edge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (meter->stop) return {};
        return Picture::save(image, target, quality, replace);
    }, [this, target](const QString &error) {
        finish();
        emit changed();
        if (!error.isEmpty()) emit notice(error);
        else {
            store_->clear();
            emit saved(target);
        }
    });
}

void ImageSession::batch(const QStringList &paths, const QString &folder, const QString &format, int edge, int quality) {
    if (active_ || paths.isEmpty() || !QDir::isAbsolutePath(folder)
        || (format != "png" && format != "jpg" && format != "bmp")) return;
    auto meter = begin("批量导出");
    enqueue(this, meter, [paths, folder, format, edge, quality, meter] {
        QStringList failed;
        int count = 0;
        for (const auto &path : paths) {
            if (meter->stop) break;
            const auto target = QDir(folder).filePath(QFileInfo(path).completeBaseName() + "-导出." + format);
            auto part = std::make_shared<Picture::Meter>();
            const auto frame = Picture::isRaster(path)
                ? Picture::readRaster(path, edge > 0 ? edge : 3072, {}, part, {}, true)
                : Picture::read(path, edge > 0 ? edge : 1000000, 1, {}, part);
            if (meter->stop) break;
            if (frame.image.isNull() || !Picture::save(frame.image, target, quality, false).isEmpty())
                failed << QFileInfo(path).fileName();
            meter->percent = 100 * ++count / paths.size();
        }
        return failed;
    }, [this, total = paths.size()](const QStringList &failed) {
        finish();
        emit changed();
        emit notice(QString("已导出 %1 / %2，不覆盖已有文件").arg(total - failed.size()).arg(total)
                    + (failed.isEmpty() ? QString() : " · 跳过 " + failed.mid(0, 3).join("、")));
    });
}
