#pragma once

#include "image_decode.h"

namespace Picture {
bool isRaster(const QString &path);
QString rasterKey(const QString &path);
Frame readRaster(const QString &path, int edge, QRect tile, const Progress &progress,
                 RasterStyle style = {}, bool exact = false);
QString buildPyramid(const QString &path, const Progress &progress);
bool removePyramid(const QString &path);
}
