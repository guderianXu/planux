#include "planux_apps.h"
#include "finder/desktop_workspace.h"
#include <QFutureWatcher>
#include <QLocale>
#include <QStorageInfo>
#include "file_tasks.h"
#include <QProcess>

void PlanuxApps::openCleaner(const QString &path)
{
    if (!path.isEmpty() && !QDir::isAbsolutePath(path)) return;
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process, [process] {
        qWarning() << "Planux Cleaner" << process->errorString();
        process->deleteLater();
    });
    process->setProcessChannelMode(QProcess::ForwardedChannels);
    process->start(QStringLiteral("/usr/bin/planux-cleaner"), path.isEmpty() ? QStringList{} : QStringList{path});
}

QObject *PlanuxApps::createBrowser(QObject *owner)
{
    auto *browser = new FinderModel(owner);
    browser->setPath(browser->homePath());
    return browser;
}

void PlanuxApps::refreshVolumes()
{
    if (refreshing_) return;
    refreshing_ = true;
    auto *watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        refreshing_ = false;
        volumes_ = watcher->result();
        watcher->deleteLater();
        homeSpace_ = volumes_.isEmpty() ? QStringLiteral("容量未知")
                                       : volumes_.first().toMap().value("space").toString();
        emit volumesChanged();
    });
    watcher->setFuture(fileTask([] {
        QStringList paths{QDir::homePath(), "/"};
        paths += DesktopWorkspace::mountedVolumes("/proc/self/mountinfo", "/sys");
        QVariantList rows;
        QSet<QString> seen;
        for (const QString &path : paths) {
            const QStorageInfo disk(path);
            if (!disk.isValid() || !disk.isReady() || seen.contains(disk.rootPath())) continue;
            seen.insert(disk.rootPath());
            const auto space = QStringLiteral("可用 %1 / %2").arg(
                QLocale().formattedDataSize(disk.bytesAvailable()), QLocale().formattedDataSize(disk.bytesTotal()));
            rows << QVariantMap{{"path", disk.rootPath()}, {"space", space}, {"readOnly", disk.isReadOnly()},
                                {"type", QString::fromUtf8(disk.fileSystemType())},
                                {"used", disk.bytesTotal() > 0 ? 1. - double(disk.bytesAvailable()) / disk.bytesTotal() : 0.}};
        }
        return rows;
    }));
}
