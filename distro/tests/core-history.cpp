// Compare the incremental path with a fresh projection after every sample.
#include "cpu_history_projection.h"
#include <cassert>

int main()
{
    QVariantList history;
    QVariantMap cache;
    for (int i = 0; i < 340; ++i) {
        QVariantList cores;
        for (int id : {0, 2, 17}) {
            if (id == 2 && i >= 42 && i < 55) continue;
            cores.append(QVariantMap{{"id", id}, {"available", i % 29 != 0},
                {"user", i % 23}, {"system", 5}, {"busy", i % 23 + 5}});
        }
        history.append(QVariantMap{{"monotonicMs", i * 500}, {"cpuCores", cores},
                                    {"gap", i % 37 == 0}});
        if (history.size() > 124) history.removeFirst();
        if (i == 130) history.remove(0, 7);
        if (i == 205) cache.clear();
        if (i % 47 == 0) continue; // superseded worker result
        const auto result = Monitor::appendCpuHistory(history, cores, cache);
        assert(result.error.isEmpty() && !result.cancelled);
        assert(result.histories == Monitor::projectCpuHistory(history, cores).histories);
        cache = result.histories;
        assert(Monitor::appendCpuHistory(history, cores, cache, [] { return true; }).cancelled);
    }
    const QVariantMap duplicate{{"id", 1}};
    assert(!Monitor::appendCpuHistory(history, {duplicate, duplicate}, cache).error.isEmpty());
}
