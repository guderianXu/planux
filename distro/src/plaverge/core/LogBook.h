#pragma once
#include <QtCore>
#include <QStandardItemModel>

class LogBook final : public QSortFilterProxyModel {
    Q_OBJECT
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY stateChanged)
    Q_PROPERTY(bool recording READ recording WRITE setRecording NOTIFY stateChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY stateChanged)
    Q_PROPERTY(int buffered READ buffered NOTIFY stateChanged)
    enum Role { Stamp = Qt::UserRole + 1, Source, Level, Message };
    struct Line { QString stamp, source, level, message; };
    QStandardItemModel rows;
    QList<Line> queue;
    QTimer batch;
    QString dir, info, source, level, query;
    bool hold = false, disk = false;
    void flush();
    void writeBatch();
    QList<QByteArray> outgoing;
    qsizetype bytes = 0, queuedChars = 0, storedChars = 0;
    bool filterAcceptsRow(int row, const QModelIndex &) const override;
    bool lessThan(const QModelIndex &a, const QModelIndex &b) const override { return a.row() < b.row(); }
    QString line(int row) const;
  public:
    LogBook();
    void initialize(const QString &path, bool enabled);
    void append(QString source, QString message);
    void attach(QProcess &process, const QString &source);
    bool paused() const { return hold; }
    bool recording() const { return disk; }
    int buffered() const { return queue.size(); }
    QString notice() const { return info; }
    void setPaused(bool value);
    void setRecording(bool value);
    Q_INVOKABLE void filter(QString origin, QString severity, QString needle, bool newest);
    Q_INVOKABLE void clear();
    Q_INVOKABLE void copy(int row);
    Q_INVOKABLE bool exportFile(const QUrl &url);
    ~LogBook() override;
  signals:
    void stateChanged();
};
