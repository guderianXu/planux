#pragma once
#include "engine.h"
#include <QImage>

namespace Media {
QVariantMap describe(const Entry &entry);
QString caption(const QString &url);
QImage thumbnail(const QString &token,int seconds=0);
}
