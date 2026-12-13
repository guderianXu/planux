#include "planux_apps.h"
#include "image_session.h"
#include "gis_raster.h"
#include "finder/desktop_workspace.h"
#include <QDBusConnection>
#include <QImageReader>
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

QObject *PlanuxApps::createViewer(QObject *owner)
{
    return new ImageSession(owner);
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

PlanuxApps::PlanuxApps(QObject *parent) : QObject(parent)
{
    auto bus = QDBusConnection::sessionBus();
    if (bus.registerService("org.planux.ImageViewer1"))
        bus.registerObject("/org/planux/ImageViewer", this,
                           QDBusConnection::ExportScriptableInvokables);
}

bool PlanuxApps::OpenImage(const QString &path)
{
    if (!path.startsWith('/') || path.contains(QChar::Null)) return false;
    const QFileInfo info(path);
    if (!info.isFile() || info.isSymLink() || !info.isReadable()) return false;
    if (!Picture::isRaster(path) && !QImageReader::supportedImageFormats().contains(info.suffix().toLower().toLatin1())) return false;
    emit imageRequested(path);
    return true;
}
