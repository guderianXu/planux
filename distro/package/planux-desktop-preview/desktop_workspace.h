#pragma once

#include "finder_model.h"
#include <QFile>
#include <QJsonObject>
#include <QPoint>
#include <QSocketNotifier>

// One desktop per Shell. Only immutable snapshots leave the GUI thread.
// The desktop never navigates its FinderModel into a child directory.
class DesktopWorkspace final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *files READ files NOTIFY ready)
    Q_PROPERTY(QVariantList icons READ icons NOTIFY layoutChanged)
    Q_PROPERTY(int pages READ pages NOTIFY layoutChanged)
    Q_PROPERTY(int page READ page NOTIFY layoutChanged)
    Q_PROPERTY(QString order READ order NOTIFY orderChanged)
public:
    explicit DesktopWorkspace(QObject *parent = nullptr);
    QObject *files() const { return files_; }
    QVariantList icons() const { return icons_; }
    int pages() const { return grid_.pages; }
    int page() const { return page_; }
    QString order() const { return order_; }

    // Grid coordinates start at the top right. Off-screen cells are paged.
    Q_INVOKABLE void viewport(int columns, int rows, int page);
    Q_INVOKABLE void arrange(const QString &order);
    Q_INVOKABLE void relocate(const QString &anchor, int column, int row);
    // Admit local URL copies only. FinderTransfers owns conflict decisions,
    // cancellation and completion. A successful drop never authorizes deletion.
    Q_INVOKABLE bool copyDrop(QObject *target, const QList<QUrl> &urls, const QString &destination);
    Q_INVOKABLE QString dragUris(const QString &path) const;
    Q_INVOKABLE bool isLocalDrag(const QList<QUrl> &urls) const;
    Q_INVOKABLE bool renameItem(const QString &path, const QString &name);

    // Map kernel block mounts to visible volumes. Roots are injectable for tests.
    static QStringList mountedVolumes(const QString &mountInfo, const QString &sysRoot);
signals:
    void ready();
    void layoutChanged();
    void orderChanged();
    void warning(const QString &message);
private:
    void scanVolumes();
    void save();
    void layout();
    struct Grid {
        QVector<int> cells;
        QHash<int,int> slotsByIndex;
        int pages = 1;
    };
    FinderModel *files_ = nullptr;
    const QString desktop_ = QDir::home().filePath("Desktop");
    QString order_ = "name";
    QStringList volumes_;
    QJsonObject positions_;
    QVariantList icons_;
    Grid grid_;
    int columns_ = 1, rows_ = 1, page_ = 0, requestedPage_ = 0;
    LatestListingTask<QJsonObject> startup_{BoundedTaskPool::Lane::Filesystem};
    LatestListingTask<QString> writer_{BoundedTaskPool::Lane::Filesystem};
    LatestListingTask<Grid> layoutTask_;
    LatestListingTask<QStringList> volumesTask_{BoundedTaskPool::Lane::Filesystem};
    QFile mountInfo_{QStringLiteral("/proc/self/mountinfo")};
    QSocketNotifier mountEvents_{QSocketNotifier::Exception};
    QTimer retryScan_;
};
