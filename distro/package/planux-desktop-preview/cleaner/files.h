#pragma once
#include "engine.h"
#include "src/finder/trash_store.h"
#include <dirent.h>
#include <linux/openat2.h>
#include <sys/statfs.h>
#include <linux/magic.h>

namespace Files {
bool within(const QString &,const QString &);
int safeOpen(const QString &,int);
bool inspect(int,const char *,struct statx &);
bool same(const Entry &,int,const char *);
qint64 deletionTime(const Entry &);
bool purge(const Entry &,int,const QByteArray &);
}
