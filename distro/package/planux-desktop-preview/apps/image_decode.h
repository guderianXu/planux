#pragma once

#include <QImage>
#include <QVariantMap>
#include <atomic>
#include <memory>

namespace Picture {
struct Meter {
    std::atomic_bool stop{false};
    std::atomic_int percent{-1};
};
using Progress = std::shared_ptr<Meter>;

struct RasterStyle {
    int bands = 0;
    int selected = 0;
    QList<QPair<double, double>> ranges;
    QVariantList transform;
    bool sparse = false;
    bool cached = false;
};

struct Frame {
    QImage image;
    QSize size;
    QVariantMap info;
    QList<QImage> animation;
    QList<int> delays;
    int pages = 1;
    QString error;
    RasterStyle raster;
    qsizetype bytes() const;
};

Frame read(const QString &path, int edge, int page, QRect tile, const Progress &progress);
QImage apply(QImage image, const QVariantList &edits);
QString save(const QImage &image, const QString &path, int quality, bool replace);
QString recognize(const QImage &image, const Progress &progress, QString &error);
}
