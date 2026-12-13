#include "renderer.h"
#include <cstdlib>
#include <utility>

Renderer::Renderer(mpv_handle *handle) {
    mpv_render_param options[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_SW)},
        {MPV_RENDER_PARAM_INVALID, nullptr}
    };
    if (mpv_render_context_create(&context_, handle, options) < 0) return;
    mpv_render_context_set_update_callback(context_, [](void *data) {
        static_cast<Renderer *>(data)->wake();
    }, this);
    start();
}

Renderer::~Renderer() {
    if (!context_) return;
    mpv_render_context_set_update_callback(context_, nullptr, nullptr);
    {
        QMutexLocker guard(&lock_);
        stopping_ = true;
        condition_.wakeOne();
    }
    wait();
    mpv_render_context_free(context_);
}

void Renderer::wake() {
    QMutexLocker guard(&lock_);
    pending_ = true;
    condition_.wakeOne();
}

void Renderer::resize(QSize size) {
    QMutexLocker guard(&lock_);
    if (size == size_) return;
    size_ = size;
    resized_ = true;
    condition_.wakeOne();
}

QImage Renderer::take() {
    QMutexLocker guard(&lock_);
    return std::exchange(latest_, QImage());
}

void Renderer::run() {
    for (;;) {
        QSize size;
        bool force;
        {
            QMutexLocker guard(&lock_);
            while (!stopping_ && !pending_ && !resized_) condition_.wait(&lock_);
            if (stopping_) return;
            size = size_;
            force = resized_;
            resized_ = pending_ = false;
        }
        const bool newFrame = mpv_render_context_update(context_) & MPV_RENDER_UPDATE_FRAME;
        if (!force && !newFrame) continue;
        if (size.isEmpty()) {
            int skip = 1;
            mpv_render_param params[] = {{MPV_RENDER_PARAM_SKIP_RENDERING, &skip}, {MPV_RENDER_PARAM_INVALID, nullptr}};
            mpv_render_context_render(context_, params);
            continue;
        }
        int dimensions[] = {size.width(), size.height()};
        size_t stride = (size.width() * 4 + 63) & ~size_t(63);
        auto *pixels = static_cast<uchar *>(std::aligned_alloc(64, stride * size.height()));
        if (!pixels) { emit failed(); return; }
        QImage image(pixels, size.width(), size.height(), stride, QImage::Format_RGB32, std::free, pixels);
        char format[] = "bgr0";
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_SW_SIZE, dimensions}, {MPV_RENDER_PARAM_SW_FORMAT, format},
            {MPV_RENDER_PARAM_SW_STRIDE, &stride}, {MPV_RENDER_PARAM_SW_POINTER, pixels},
            {MPV_RENDER_PARAM_INVALID, nullptr}
        };
        if (mpv_render_context_render(context_, params) < 0) { emit failed(); return; }
        for (int row = 0; row < size.height(); ++row) {
            auto *line = reinterpret_cast<QRgb *>(pixels + row * stride);
            for (int column = 0; column < size.width(); ++column)
                line[column] |= 0xff000000u;
        }
        bool notify;
        {
            QMutexLocker guard(&lock_);
            notify = latest_.isNull();
            latest_ = std::move(image);
        }
        if (notify) emit available();
    }
}
