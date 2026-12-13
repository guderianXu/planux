#pragma once
#include <QObject>
#include <QRect>
#include <QVariant>
#include <functional>
#include <memory>

class QWaylandCompositor;
class QWaylandOutput;
class QWaylandSurface;
class QWindow;
struct wl_global;
struct wl_client;

// Clients see connector outputs. The owned Shell has one logical canvas.
class NativeOutputs final : public QObject {
public:
    using Geometry = std::function<QRect(QWaylandSurface *)>;
    NativeOutputs(QWaylandCompositor *compositor, QWaylandOutput *canvas,
                  QWindow *window, Geometry geometry);
    ~NativeOutputs() override;
    void apply(const QVariantList &outputs);
    void updateSurfaces();
    void startFrame(const QString &name);
    void finishFrame(const QString &name);
    void schedule();
    static bool visible(const wl_client *, const wl_global *, const void *canvas, qint64 shellPid);
    static const void *binding(QWaylandOutput *output);
    static QWaylandOutput *createSceneOutput(QWaylandCompositor *, QWindow *);
protected:
    bool eventFilter(QObject *, QEvent *) override;
private:
    struct State;
    std::unique_ptr<State> d;
};
