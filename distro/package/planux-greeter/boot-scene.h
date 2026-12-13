#pragma once

#include <QImage>

// Off-screen only. The same renderer drives early fbdev and the host preview.
class BootScene {
public:
    BootScene(QSize size, const QString &svg);
    bool valid() const { return !mark.isNull() && !background.isNull(); }
    QImage firstFrame() const { return background.copy(); }
    // previous is negative for a new framebuffer or a non-sequential preview.
    QRect paint(QImage &frame, double seconds, double previous = -1) const;

private:
    QImage background, mark;
    double scale;
    void paintIntro(QPainter &p, double t) const;
};
