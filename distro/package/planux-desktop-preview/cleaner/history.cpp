#include "engine.h"
#include <sqlite3.h>

// Keep aggregates only. A history row cannot be used to reconstruct a deletion plan.
QVariantList history(const QString &root, qint64 free, const QString &note, bool store) {
    QVariantList rows;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    sqlite3 *db = nullptr;
    if (!QDir().mkpath(dir) || sqlite3_open_v2(QFile::encodeName(dir+"/usage.sqlite"), &db,
            SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOFOLLOW,nullptr)!=SQLITE_OK) {
        sqlite3_close(db);
        return {"无法打开历史数据库"};
    }
    sqlite3_busy_timeout(db,1500);
    qint64 previous=-1;
    auto run = [&](const char *sql, bool insert) {
        sqlite3_stmt *s=nullptr;
        if (sqlite3_prepare_v2(db,sql,-1,&s,nullptr)!=SQLITE_OK) return false;
        sqlite3_bind_text(s,1,root.toUtf8(),-1,SQLITE_TRANSIENT);
        if (insert) {
            sqlite3_bind_int64(s,2,free);
            sqlite3_bind_text(s,3,note.toUtf8(),-1,SQLITE_TRANSIENT);
        }
        int rc;
        while ((rc=sqlite3_step(s))==SQLITE_ROW) {
            const auto current=sqlite3_column_int64(s,1);
            if (!rows.isEmpty() && previous>=0 && current>=0 && previous!=current) {
                rows.last()=rows.last().toString()+"   ·   较上次可用空间"
                    + (previous>current?"增加 ":"减少 ")+sizeText(qAbs(previous-current));
            }
            previous=current;
            rows << QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s,0)))
                + "    可用 "+sizeText(sqlite3_column_int64(s,1))+"    "
                + QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s,2)));
        }
        sqlite3_finalize(s);
        return rc==SQLITE_DONE;
    };
    if (sqlite3_exec(db,"CREATE TABLE IF NOT EXISTS usage(root TEXT,free INTEGER,note TEXT,at TEXT)",nullptr,nullptr,nullptr)
        || (store && !run("INSERT INTO usage VALUES(?,?,?,datetime('now','localtime'))",true))
        || !run("SELECT at,free,note FROM usage WHERE root=? ORDER BY rowid DESC LIMIT 100",false))
        rows << "历史记录读写失败";
    if (store) sqlite3_exec(db,"DELETE FROM usage WHERE rowid <= (SELECT rowid FROM usage ORDER BY rowid DESC LIMIT 1 OFFSET 2000)",nullptr,nullptr,nullptr);
    sqlite3_close(db);
    return rows;
}
