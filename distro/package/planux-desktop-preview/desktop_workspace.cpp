#include "desktop_workspace.h"
#include "finder_clipboard.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <limits>

namespace {
constexpr int Empty = std::numeric_limits<int>::max();

QString preferences() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
        + "/planux/desktop-layout.json";
}

}

DesktopWorkspace::DesktopWorkspace(QObject *parent) : QObject(parent) {
    startup_.request([path = desktop_] {
        if (!QDir().mkpath(path)) throw std::runtime_error("无法创建桌面目录");
        QFile config(preferences());
        if (!config.open(QIODevice::ReadOnly)) return QJsonObject{};
        return QJsonDocument::fromJson(config.read(4 * 1024 * 1024)).object();
    }, [this](QJsonObject state, const QString &error) {
        if (!error.isEmpty()) emit warning(error);
        positions_ = state.value("positions").toObject();
        order_ = state.value("order").toString();
        if (order_ != "manual" && order_ != "kind") order_ = "name";
        files_ = new FinderModel(this, desktop_);
        if (order_ == "kind") files_->sortByColumn(3);
        connect(files_, &FinderModel::operationFailed, this, &DesktopWorkspace::warning);
        connect(files_, &QAbstractItemModel::modelReset, this, &DesktopWorkspace::layout);
        emit ready();
        emit orderChanged();
        layout();
        // Linux signals mount-table changes via POLLPRI. Normal read readiness
        // is permanent on procfs and would keep the event loop awake.
        connect(&retryScan_, &QTimer::timeout, this, &DesktopWorkspace::scanVolumes);
        retryScan_.setSingleShot(true);
        retryScan_.setInterval(3000);
        if (mountInfo_.open(QIODevice::ReadOnly)) {
            connect(&mountEvents_, &QSocketNotifier::activated, this, &DesktopWorkspace::scanVolumes);
            mountEvents_.setSocket(mountInfo_.handle());
            mountEvents_.setEnabled(true);
        }
        scanVolumes();
    });
}

QStringList DesktopWorkspace::mountedVolumes(const QString &mountInfo, const QString &sysRoot) {
    QFile mounts(mountInfo);
    if (!mounts.open(QIODevice::ReadOnly)) throw std::runtime_error("无法读取挂载信息");
    QStringList paths;
    // /proc files report size zero. Decode escaped delimiters after splitting.
    const auto contents = mounts.readAll();
    if (mounts.error() != QFileDevice::NoError) throw std::runtime_error("无法读取挂载信息");
    for (auto line : contents.split('\n')) {
        const auto fields = line.split(' ');
        const int separator = fields.indexOf("-");
        if (separator < 6 || separator + 2 >= fields.size()
            || !fields[separator + 2].startsWith("/dev/")) continue;
        auto raw = fields[4];
        raw.replace("\\040", " ").replace("\\011", "\t").replace("\\012", "\n").replace("\\134", "\\");
        const QString path = QFile::decodeName(raw);
        if (path == "/" || path == "/data" || path == "/boot" || path.startsWith("/boot/")
            || path == QDir::homePath() || !path.startsWith('/')) continue;
        const auto device = QFileInfo(sysRoot + "/dev/block/" + QString::fromLatin1(fields[2])).canonicalFilePath();
        bool external = device.contains("/usb") || device.contains("/thunderbolt");
        for (const auto &base : {device, QFileInfo(device).absolutePath()}) {
            if (device.isEmpty()) break;
            QFile flag(base + "/removable");
            if (flag.open(QIODevice::ReadOnly) && flag.read(1) == "1") external = true;
        }
        // Some virtual/bridged disks lack a removable flag. Keep the common
        // user mount roots as a fallback, without exposing system partitions.
        if (external || path.startsWith("/media/") || path.startsWith("/run/media/"))
            paths.append(path);
    }
    paths.removeDuplicates();
    paths.sort();
    return paths;
}

void DesktopWorkspace::scanVolumes() {
    // LatestListingTask keeps one replacement if a mount changes mid-scan.
    // Dropping a busy request would lose the last notification in a burst.
    retryScan_.stop();
    volumesTask_.request([path = mountInfo_.fileName()] { return mountedVolumes(path, "/sys"); },
        [this](QStringList next, const QString &error) {
            if (!mountEvents_.isEnabled() || !error.isEmpty()) retryScan_.start();
            if (!error.isEmpty() || next == volumes_) return;
            volumes_ = std::move(next);
            layout();
        });
}

void DesktopWorkspace::save() {
    const QJsonObject state{{"order", order_}, {"positions", positions_}};
    writer_.request([state]() -> QString {
        QSaveFile out(preferences());
        const auto bytes = QJsonDocument(state).toJson(QJsonDocument::Compact);
        if (!QDir().mkpath(QFileInfo(out.fileName()).absolutePath()) ||
            !out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit())
            return QStringLiteral("无法保存桌面图标位置");
        return {};
    }, [this](const QString &failure, const QString &error) {
        if (!error.isEmpty() || !failure.isEmpty()) emit warning(error.isEmpty() ? failure : error);
    });
}

void DesktopWorkspace::viewport(int columns, int rows, int page) {
    columns = qBound(1, columns, 256);
    rows = qBound(1, rows, 256);
    if (columns_ == columns && rows_ == rows && requestedPage_ == page) return;
    columns_ = columns;
    rows_ = rows;
    requestedPage_ = qMax(0, page);
    layout();
}

void DesktopWorkspace::arrange(const QString &order) {
    if (!files_ || (order != "name" && order != "kind" && order != "manual")) return;
    order_ = order;
    requestedPage_ = 0;
    const int column = order == "kind" ? 3 : 0;
    if (files_->sortColumn() != column) files_->sortByColumn(column);
    emit orderChanged();
    save();
    layout();
}

void DesktopWorkspace::layout() {
    if (!files_) return;
    // Index is the worker-sorted snapshot. Build the packing off the event
    // loop; only the current page needs QML delegates and presentation roles.
    const auto index = files_->directoryIndex();
    const auto saved = order_ == "manual" ? positions_ : QJsonObject{};
    const int rows = rows_, cols = columns_, capacity = rows * cols;
    const int drives = volumes_.size(), count = index.size();
    layoutTask_.request([=] {
        Grid grid;
        grid.pages = qMax(1, (count + drives + capacity - 1) / capacity);
        grid.cells.fill(Empty, grid.pages * capacity);
        for (int i = 0; i < drives; ++i) grid.cells[i] = -1 - i;
        for (auto it = saved.begin(); it != saved.end(); ++it) {
            const int id = index.value(it.key(), -1);
            const auto xyz = it.value().toArray();
            if (id < 0 || xyz.size() != 3) continue;
            const int x = xyz[0].toInt(-1), y = xyz[1].toInt(-1), page = xyz[2].toInt(-1);
            if (x < 0 || x >= cols || y < 0 || y >= rows || page < 0 || page >= grid.pages) continue;
            const int cell = page * capacity + x * rows + y;
            if (grid.cells[cell] != Empty) continue;
            grid.cells[cell] = id;
            grid.slotsByIndex.insert(id, cell);
        }
        int free = 0;
        for (int i = 0; i < count; ++i) {
            if (grid.slotsByIndex.contains(i)) continue;
            while (grid.cells[free] != Empty) ++free;
            grid.cells[free] = i;
            grid.slotsByIndex.insert(i, free++);
        }
        return grid;
    }, [this, capacity, rows](Grid result, const QString &error) {
        if (!error.isEmpty()) { emit warning(error); return; }
        grid_ = std::move(result);
        page_ = requestedPage_ = qMin(requestedPage_, grid_.pages - 1);
        QVariantList next;
        for (int cell = 0; cell < capacity; ++cell) {
            const int id = grid_.cells.at(page_ * capacity + cell);
            if (id == Empty) continue;
            QVariantMap icon{{"column", cell / rows}, {"row", cell % rows}, {"index", id}, {"volume", id < 0}};
            if (id < 0) {
                const QString path = volumes_.at(-1 - id);
                icon.insert("path", path);
                icon.insert("name", QFileInfo(path).fileName());
                icon.insert("directory", true);
            } else {
                const auto item = files_->index(id);
                if (!item.isValid()) continue;
                icon.insert("path", item.data(FinderModel::PathRole));
                icon.insert("name", item.data(FinderModel::NameRole));
                icon.insert("directory", item.data(FinderModel::IsDirectoryRole));
                icon.insert("family", item.data(FinderModel::IconFamilyRole));
                icon.insert("badge", item.data(FinderModel::FormatBadgeRole));
                icon.insert("link", item.data(FinderModel::LinkStateRole));
            }
            next.append(icon);
        }
        if (next != icons_) icons_ = std::move(next);
        emit layoutChanged();
    });
}

void DesktopWorkspace::relocate(const QString &anchor, int column, int row) {
    if (!files_ || layoutTask_.busy() || files_->loading() || column < 0 || column >= columns_
        || row < 0 || row >= rows_) return;
    const auto index = files_->directoryIndex();
    const int from = grid_.slotsByIndex.value(index.value(anchor, -1), -1);
    const int capacity = rows_ * columns_, to = page_ * capacity + column * rows_ + row;
    if (from < 0 || from == to || grid_.cells.value(to, -1) < 0) return;
    auto placed = positions_;
    const auto remember = [&](const QString &path, int cell) {
        placed.insert(path, QJsonArray{cell % capacity / rows_, cell % rows_, cell / capacity});
    };
    auto paths = files_->selectedPaths();
    if (!paths.contains(anchor)) paths = {anchor};
    QSet<int> moving;
    for (const auto &path : paths) moving.insert(index.value(path, -1));
    for (const auto &path : paths) {
        const int start = grid_.slotsByIndex.value(index.value(path, -1), -1);
        if (start < 0) return;
        const int x = start % capacity / rows_ + column - from % capacity / rows_;
        const int y = start % rows_ + row - from % rows_;
        if (x < 0 || x >= columns_ || y < 0 || y >= rows_ || start / capacity != page_) return;
        const int target = page_ * capacity + x * rows_ + y;
        const int displaced = grid_.cells[target];
        if (displaced < 0) return;
        if (displaced != Empty && !moving.contains(displaced)) {
            if (paths.size() > 1) return;
            remember(files_->pathAt(displaced), start);
        }
        remember(path, target);
    }
    positions_ = placed;
    order_ = "manual";
    emit orderChanged();
    save();
    layout();
}

QString DesktopWorkspace::dragUris(const QString &path) const {
    if (!files_ || files_->indexForPath(path) < 0) return {};
    const auto paths = files_->isSelected(path) ? files_->selectedPaths() : QStringList{path};
    QStringList uris;
    for (const auto &p : paths) uris.append(QUrl::fromLocalFile(p).toString(QUrl::FullyEncoded));
    return uris.join("\r\n") + "\r\n";
}

bool DesktopWorkspace::isLocalDrag(const QList<QUrl> &urls) const {
    const auto paths = FinderClipboard::localPaths(urls);
    if (!files_ || paths.isEmpty()) return false;
    for (const auto &p : paths) if (files_->indexForPath(p) < 0) return false;
    return true;
}

bool DesktopWorkspace::copyDrop(QObject *target, const QList<QUrl> &urls, const QString &destination) {
    auto model = qobject_cast<FinderModel *>(target);
    const auto paths = FinderClipboard::localPaths(urls);
    if (!model || model->operationBusy() || paths.isEmpty() || !model->canCreateFolder()) return false;
    if (destination != model->currentPath() && (model != files_ || files_->indexForPath(destination) < 0))
        return false;
    for (const auto &path : paths) {
        if (QFileInfo(path).absolutePath() == destination || path == destination
            || destination.startsWith(path + '/')) return false;
    }
    return model->transfers()->start(paths, destination, false);
}

bool DesktopWorkspace::renameItem(const QString &path, const QString &name) {
    if (!files_ || files_->operationBusy() || files_->indexForPath(path) < 0
        || !files_->renamePath(path, name)) return false;
    if (positions_.contains(path)) {
        positions_.insert(QDir(desktop_).filePath(name), positions_.take(path));
        save();
        layout();
    }
    return true;
}
