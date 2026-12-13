#pragma once

#include "planuxwindowstyle.h"
#include <QFont>
#include <QGuiApplication>
#include <QQuickWindow>

namespace PlanuxFrame {
inline void configureTypography()
{
    QFont ui = QGuiApplication::font();
    ui.setFamilies({QStringLiteral("Inter"), QStringLiteral("Noto Sans CJK SC")});
    ui.setPixelSize(bodySize);
    ui.setHintingPreference(QFont::PreferVerticalHinting);
    ui.setStyleStrategy(QFont::PreferAntialias);
    QGuiApplication::setFont(ui);
    // Render small UI glyphs at the window's own device pixel ratio.
    // Leave output scaling and buffer sizes to the Wayland platform.
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
}
}
