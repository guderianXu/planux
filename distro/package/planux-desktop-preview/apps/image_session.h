#pragma once

#include "image_decode.h"
#include <QObject>
#include <QTimer>
#include <QUrl>

class ImageSession final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QUrl source READ source NOTIFY changed)
    Q_PROPERTY(QUrl detail READ detail NOTIFY changed)
    Q_PROPERTY(QRect region READ region NOTIFY changed)
    Q_PROPERTY(QSize dimensions READ dimensions NOTIFY changed)
    Q_PROPERTY(QVariantMap info READ info NOTIFY changed)
    Q_PROPERTY(QString task READ task NOTIFY changed)
    Q_PROPERTY(int progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(int pages READ pages NOTIFY changed)
    Q_PROPERTY(bool animated READ animated NOTIFY changed)
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    Q_PROPERTY(bool canDetail READ canDetail NOTIFY changed)
    Q_PROPERTY(int bands READ bands NOTIFY changed)
    Q_PROPERTY(int selectedBand READ selectedBand NOTIFY changed)
    Q_PROPERTY(bool hasPyramid READ hasPyramid NOTIFY changed)
    Q_PROPERTY(bool sparse READ sparse NOTIFY changed)
    Q_PROPERTY(bool readingDetail READ readingDetail NOTIFY changed)
    Q_PROPERTY(QVariantList affine READ affine NOTIFY changed)
    Q_PROPERTY(bool choosing READ choosing NOTIFY changed)
public:
    explicit ImageSession(QObject *owner);
    ~ImageSession() override;
    QUrl source() const { return source_; }
    QUrl detail() const { return detail_; }
    QRect region() const { return region_; }
    QSize dimensions() const { return size_; }
    QVariantMap info() const { return original_.info; }
    QString task() const { return task_; }
    int progress() const { return progress_; }
    int pages() const { return original_.pages; }
    bool animated() const { return original_.animation.size() > 1; }
    bool playing() const { return animation_.isActive(); }
    bool canDetail() const;
    int bands() const { return original_.raster.bands; }
    int selectedBand() const { return original_.raster.selected; }
    bool hasPyramid() const { return original_.raster.cached; }
    bool sparse() const { return detail_.isEmpty() ? original_.raster.sparse : sparseDetail_; }
    bool readingDetail() const { return bool(detailWork_); }
    QVariantList affine() const { return original_.raster.transform; }
    Q_INVOKABLE void selectBand(int band);
    Q_INVOKABLE void changePyramid(bool remove);
    bool choosing() const { return !request_.isEmpty(); }
    Q_INVOKABLE bool choose(const QString &mode, const QString &path, const QString &format);
    Q_INVOKABLE void dismissChooser();
    Q_INVOKABLE void load(const QString &path, int edge, int page);
    Q_INVOKABLE void preload(const QStringList &paths);
    Q_INVOKABLE void zoomRegion(QRectF rect, int edge);
    Q_INVOKABLE void toggleAnimation();
    Q_INVOKABLE void reset();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void paste();
    Q_INVOKABLE void copy();
    Q_INVOKABLE void ocr();
    Q_INVOKABLE void render(const QVariantList &edits);
    Q_INVOKABLE void exportTo(const QString &path, int edge, int quality, bool replace);
    Q_INVOKABLE void batch(const QStringList &paths, const QString &folder, const QString &format, int edge, int quality);
signals:
    void changed();
    void progressChanged();
    void failed(QString error);
    void notice(QString message);
    void recognized(QString text);
    void saved(QString path);
    void pasted();
    void chosen(QString mode, QStringList paths);
private slots:
    void chooserResponse(uint response, const QVariantMap &results);
private:
    QString request_, mode_;
    bool listen(const QString &handle);
    struct Store;
    std::shared_ptr<Store> store_;
    Picture::Frame original_;
    QImage displayed_;
    QImage detailPixels_;
    QString path_, task_, key_;
    QSize size_;
    QUrl source_, detail_;
    QRect region_;
    bool sparseDetail_ = false;
    void loadBand(QString path, int edge, int page, int band);
    QTimer timer_, animation_;
    int edge_ = 0, page_ = 1, progress_ = -1, index_ = 0;
    QVariantList edits_;
    Picture::Progress active_, warming_, detailWork_;
    Picture::Progress begin(const QString &name);
    void stopDetail();
    void finish();
    void display(const QImage &image);
    void showFrame(int index);
    void accept(Picture::Frame frame);
};
