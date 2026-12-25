#pragma once
#include <QTimer>
#include <QVariantMap>

// Only the controller's QProcess::finished signal may schedule a restart.
// A stable minute earns a fresh retry budget without an extra wakeup.
class CoreRecovery {
    int failures = 0;

  public:
    QTimer timer;
    QVariantMap resumeProxy;
    CoreRecovery() { timer.setSingleShot(true); }
    void reset() {
        timer.stop();
        resumeProxy.clear();
        failures = 0;
    }
    int nextDelay(qint64 uptimeMs) {
        if (uptimeMs >= 60000)
            failures = 0;
        if (failures >= 3)
            return 0;
        return 1000 << failures++;
    }
};
