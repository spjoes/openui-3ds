#include "openui3ds/canvas.hpp"

#include <cmath>

namespace openui3ds {

void Canvas::drawRoundedRect(float x, float y, float w, float h, float radius, Color color, float depth) {
    if (radius <= 0.5f || w < radius * 2.0f || h < radius * 2.0f) {
        drawRect(x, y, w, h, color, depth);
        return;
    }
    // Three rects for the cross, a circle in each corner
    drawRect(x + radius, y, w - 2.0f * radius, h, color, depth);
    drawRect(x, y + radius, radius, h - 2.0f * radius, color, depth);
    drawRect(x + w - radius, y + radius, radius, h - 2.0f * radius, color, depth);
    drawCircle(x + radius, y + radius, radius, color, depth);
    drawCircle(x + w - radius, y + radius, radius, color, depth);
    drawCircle(x + radius, y + h - radius, radius, color, depth);
    drawCircle(x + w - radius, y + h - radius, radius, color, depth);
}

void Canvas::drawPieSlice(float cx, float cy, float radius, float startAngleRad, float endAngleRad, Color color, float depth) {
    float span = endAngleRad - startAngleRad;
    if (span <= 0.001f) return;
    int steps = static_cast<int>(std::ceil(span / 0.16f));
    if (steps < 2) steps = 2;
    if (steps > 48) steps = 48;
    float step = span / static_cast<float>(steps);
    for (int i = 0; i < steps; ++i) {
        float a0 = startAngleRad + step * static_cast<float>(i);
        float a1 = startAngleRad + step * static_cast<float>(i + 1);
        float x1 = cx + std::cos(a0) * radius;
        float y1 = cy + std::sin(a0) * radius;
        float x2 = cx + std::cos(a1) * radius;
        float y2 = cy + std::sin(a1) * radius;
        drawTriangle(cx, cy, x1, y1, x2, y2, color, depth);
    }
}

} // namespace openui3ds
