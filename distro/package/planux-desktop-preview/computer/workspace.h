#pragma once
#include <QJsonObject>
#include <QLocalSocket>
#include <QLocalServer>
#include <QPointer>
#include <QProcess>
#include <QQuickPaintedItem>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QtWaylandCompositor/QWaylandCompositor>
#include <QtWaylandCompositor/QWaylandView>
#include <memory>

class ClientKeyboard;
class GuestGpu;
class WaylandPointerCapture;
class QWaylandXdgSurface;
class QWaylandXdgPopup;

// One instance per process. Only the trusted preview can change control state.
// Socket requests address guest pixels, never host coordinates or host devices.
class Workspace : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString application READ application CONSTANT)
    Q_PROPERTY(QString problem READ problem NOTIFY stateChanged)
    Q_PROPERTY(double ratio READ ratio NOTIFY stateChanged)
    Q_PROPERTY(QString profileMode READ profileMode CONSTANT)
    Q_PROPERTY(bool shared READ shared CONSTANT)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged)
public:
    Workspace();
    ~Workspace() override;
    void paint(QPainter *) override;
    QString state() const { return mode; }
    QString application() const { return app; }
    QString problem() const { return failure; }
    double ratio() const { return double(W)/H; }
    QString profileMode() const { return qEnvironmentVariable("PLANUX_PROFILE","temporary"); }
    bool shared() const { return qEnvironmentVariableIsSet("PLANUX_PROFILE"); }
    int controlRevision() const { return generation; }
    int frameRevision() const { return frameId; }
    QImage thumbnail() const { return frame.scaled(480,300,Qt::KeepAspectRatio,Qt::SmoothTransformation); }
    bool ready() const { return !frame.isNull(); }

    // UI thread only. Approval starts the guest asynchronously. 'ready' means
    // its first readable buffer arrived. Closing the preview revokes the grant.
    Q_INVOKABLE void approve();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void takeover();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void stop();

signals:
    void stateChanged();

protected:
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void hoverMoveEvent(QHoverEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void focusOutEvent(QFocusEvent *) override;

private:
    struct Layer {
        QPointer<QWaylandView> view;
        QPointer<QWaylandXdgSurface> xdg;
        QPointer<QWaylandXdgPopup> popup;
        QPointer<QWaylandSurface> parent;
        QPoint offset;
        QRect bounds;
    };
    void attach(QWaylandSurface *surface);
    Layer *layer(QWaylandSurface *surface);
    void render();
    void transition(const QString &next);
    void fail(const QString &why);
    void receive();
    void reply(QJsonObject result);
    void handle(const QJsonObject &request);
    bool point(QPoint position, bool relativeMove = false);
    void motion(const Layer &target, QPointF position, QPointF delta);
    void releaseInput();
    void sendKey(int key, Qt::KeyboardModifiers modifiers);
    QPoint guestPoint(QPointF local) const;

    void connectBrowser();
    void sendBrowser(QJsonObject r);
    QLocalServer native;
    QPointer<QLocalSocket> extension;
    int requestNumber=0, controlEpoch=0, frameId=0;
    bool waiting=false;
    int W=1024,H=640;
    QString app, mode = "pending", failure;
    QTemporaryDir directory;
    QProcess guest;
    QLocalSocket channel;
    QWaylandCompositor *server = nullptr;
    std::unique_ptr<GuestGpu> gpu;
    std::unique_ptr<WaylandPointerCapture> pointerCapture;
    bool pointerLocked = false;
    QPointF lastSample{-1, -1};
    std::unique_ptr<ClientKeyboard> keyboard;
    QList<Layer> layers;
    QTimer redraw;
    QThreadPool encoder;
    QImage frame;
    QPoint cursor{-1,-1};
    Qt::MouseButton held = Qt::NoButton;
    QSet<int> heldKeys;
    int generation = 0;
    bool encoding = false;
};
