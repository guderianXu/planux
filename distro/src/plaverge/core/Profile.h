#pragma once
#include <QtCore>
QByteArray profile(const QByteArray &input, bool tun, const QString &secret, int port = 7897, int api = 19091,
                   const QString &mode = "rule", const QVariantMap &options = {});
