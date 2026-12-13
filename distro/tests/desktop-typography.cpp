#include "planux_typography.h"
#include <QTextLayout>
#include <QDebug>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    PlanuxFrame::configureTypography();
    QFont font = app.font();
    if (font.pixelSize() != PlanuxFrame::bodySize ||
        QQuickWindow::textRenderType() != QQuickWindow::NativeTextRendering ||
        !qFuzzyCompare(app.devicePixelRatio(), qgetenv("QT_SCALE_FACTOR").toDouble()))
        return 1;

    for (const auto weight : {QFont::Normal, QFont::Medium, QFont::Bold}) {
        font.setWeight(weight);
        const QString style = weight == QFont::Normal ? "Regular" : weight == QFont::Medium ? "Medium" : "Bold";
        QTextLayout layout(QStringLiteral("Plaos 窗口"), font);
        layout.beginLayout();
        layout.createLine();
        layout.endLayout();
        bool latin = false, han = false;
        for (const auto &run : layout.glyphRuns()) {
            const auto face = run.rawFont();
            if (face.styleName() != style || run.glyphIndexes().contains(0)) {
                qCritical() << "Unexpected glyphs or weight:" << face.familyName() << face.styleName() << style;
                return 1;
            }
            latin |= face.familyName() == "Inter";
            han |= face.familyName() == "Noto Sans CJK SC";
        }
        if (!latin || !han)
            return 1;
    }
    qInfo() << "Mixed-script font checks passed at scale" << app.devicePixelRatio();
}
