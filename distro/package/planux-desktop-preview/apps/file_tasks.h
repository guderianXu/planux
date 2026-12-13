#pragma once
#include <QPromise>
#include <QThreadPool>
#include <memory>

// The shell only needs Qt Core for background jobs. Never capture the UI owner.
template<typename Work>
auto fileTask(Work work)
{
    auto promise = std::make_shared<QPromise<decltype(work())>>();
    auto future = promise->future();
    QThreadPool::globalInstance()->start([promise, work] {
        promise->start();
        if (!promise->isCanceled()) promise->addResult(work());
        promise->finish();
    });
    return future;
}
