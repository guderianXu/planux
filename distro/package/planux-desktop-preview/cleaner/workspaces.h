#pragma once
#include "engine.h"
#include <memory>

// Serialized by the same worker as Engine. A workspace command never changes
// the ordinary disk scan, its working directory or its pending deletion plan.
class Workspaces {
    struct Candidate {
        int scan, item;
        QString group, name, impact, project;
        bool movable;
    };
    QVector<std::shared_ptr<Engine>> scans;
    QVector<Candidate> entries;
    QVariantList summary;
    QVector<int> pending;
    QString status, guard;
    void analyze(Engine &engine, bool global, Control &control);
    QVariantMap page(const QVariantMap &args, bool review = false) const;

  public:
    QVariantMap request(const QString &op, const QVariantMap &args, Control &control);
};
