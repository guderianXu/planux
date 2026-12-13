#pragma once

#include <QImage>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>
#include <mpv/render.h>

class Renderer final : public QThread {
    Q_OBJECT
public:
    explicit Renderer(mpv_handle *handle);
    ~Renderer() override;
    bool valid() const { return context_ != nullptr; }
    void resize(QSize size);
    QImage take();
signals:
    void available();
    void failed();
private:
    void run() override;
    void wake();
    mpv_render_context *context_ = nullptr;
    QMutex lock_;
    QWaitCondition condition_;
    QSize size_;
    QImage latest_;
    bool stopping_ = false, pending_ = false, resized_ = false;
};
