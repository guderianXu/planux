#pragma once
#include <QtCore>
#include <QDebug>

// Only installed system programs, literal arguments, bounded wait. No shell.
inline QByteArray runTool(const QString &exe,const QStringList &args,int timeout=3500,bool smart=false) {
    if (!QFileInfo(exe).isExecutable()) return {};
    QProcess process;
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(exe,args,QIODevice::ReadOnly);
    if (!process.waitForFinished(timeout)) { process.kill(); process.waitForFinished(); return {}; }
    if (process.exitStatus()!=QProcess::NormalExit || (smart?(process.exitCode()&7):process.exitCode())
        || process.bytesAvailable()>8*1024*1024) return {};
    return process.readAllStandardOutput();
}
