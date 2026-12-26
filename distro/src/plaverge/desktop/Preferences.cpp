#include "../Controller.h"
#include <QClipboard>
#include <QGuiApplication>

namespace {
#ifdef Q_OS_WIN
const QString runKey = R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)";
QString startupCommand() {
    return "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --autostart";
}
#else
QString startupFile() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/autostart/plaverge.desktop";
}
#endif
}
bool Controller::validOption(const QString &key, const QVariant &value) {
    if (key == "stack")
        return QStringList{"default","mixed","gvisor","system"}.contains(value.toString());
    if (key == "mtu")
        return QStringList{"auto","1280","1400","1500","9000"}.contains(value.toString());
    if (key == "find-process-mode")
        return QStringList{"strict","always","off"}.contains(value.toString());
    if (key == "log-level")
        return QStringList{"silent", "error", "warning", "info", "debug"}.contains(value.toString());
    if (key == "resolver") {
        const QHostAddress ip(value.toString());
        return value.toString().isEmpty() || (ip.protocol() == QAbstractSocket::IPv4Protocol &&
                !ip.isMulticast() && ip != QHostAddress::AnyIPv4 && ip != QHostAddress::Broadcast);
    }
    return key == "ipv6" || key == "unified-delay" || key == "tcp-concurrent";
}

void Controller::readPreferences() {
    QSettings settings;
    lite = settings.value("lite", false).toBool();
    for (auto it = options.begin(); it != options.end(); ++it) {
        auto value = settings.value("core/" + it.key(), it.value());
        if (validOption(it.key(), value))
            it.value() = it.value().userType() == QMetaType::Bool ? QVariant(value.toBool()) : QVariant(value.toString());
    }
#ifdef Q_OS_WIN
    autostart = QSettings(runKey, QSettings::NativeFormat).value("PlaVerge").toString() == startupCommand();
#else
    autostart = QFile::exists(startupFile());
#endif
}

void Controller::setOption(const QString &key, const QVariant &value) {
    if (running() || working() || recovering() || !options.contains(key))
        return;
    if (!validOption(key, value))
        return finish("请输入有效的 DNS 服务器 IPv4 地址");
    QSettings settings;
    settings.setValue("core/" + key, value);
    settings.sync();
    if (settings.status() != QSettings::NoError)
        return finish("无法保存内核设置");
    options[key] = value;
    finish("已保存，下次启动核心时生效");
}

void Controller::setAutostart(bool enabled) {
    if (working() || autostart == enabled)
        return;
#ifdef Q_OS_WIN
    QSettings run(runKey, QSettings::NativeFormat);
    if (enabled)
        run.setValue("PlaVerge", startupCommand());
    else
        run.remove("PlaVerge");
    run.sync();
    bool ok = run.status() == QSettings::NoError;
#else
    bool ok;
    if (enabled) {
        QSaveFile file(startupFile());
        const QByteArray data = "[Desktop Entry]\nType=Application\nName=PlaVerge\nExec=/usr/bin/plaverge --autostart\n";
        ok = QDir().mkpath(QFileInfo(startupFile()).absolutePath()) && file.open(QIODevice::WriteOnly)
             && file.write(data) == data.size() && file.commit();
    } else
        ok = QFile::remove(startupFile());
#endif
    if (ok)
        autostart = enabled;
    finish(ok ? "已保存登录启动设置" : "无法修改登录启动设置");
}

void Controller::copyEnvironment(const QString &shell) {
    QStringList lines;
    const auto url = QString("http://127.0.0.1:%1").arg(mixedPort);
    for (QString key : {QString("http_proxy"), QString("https_proxy")}) {
        if (shell == "PowerShell")
            lines << "$env:" + key + " = '" + url + "'";
        else if (shell == "CMD")
            lines << "set " + key + "=" + url;
        else
            lines << "export " + key + "='" + url + "'";
    }
    QGuiApplication::clipboard()->setText(lines.join('\n'));
}
