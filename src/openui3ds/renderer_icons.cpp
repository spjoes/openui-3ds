// Icons: there's no lucide font on the 3DS, so common lucide names map onto a small set of
// vector glyphs drawn with canvas primitives on a 16x16 grid. Anything else falls back to the
// icon category's glyph, then to the name's initial in a ring.
#include "renderer_internal.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace openui3ds {
namespace detail {

namespace {

enum class Glyph {
    Check, X, Plus, Minus, Star, Heart, Home, User, Users, Mail, Phone, Calendar, Clock, Search,
    Settings, Info, Alert, Up, Down, Left, Right, TrendUp, TrendDown, Dollar, CreditCard, Cart,
    Pin, Globe, Bolt, Bell, Lock, Shield, BarChart, LineChart, PieChart, File, Sun, Cloud, Rocket,
    Trash, Edit, Download, Upload, Image, Message, Eye, Play, Award, Briefcase, Package, Flag,
    Target, Percent, Code, Letter
};

// First keyword contained in the name wins, so specific names come before general ones.
const std::pair<const char*, Glyph> kNames[] = {
    {"check", Glyph::Check}, {"circle-x", Glyph::X}, {"x-circle", Glyph::X}, {"close", Glyph::X},
    {"plus", Glyph::Plus}, {"minus", Glyph::Minus}, {"star", Glyph::Star}, {"heart", Glyph::Heart},
    {"health", Glyph::Heart}, {"home", Glyph::Home}, {"house", Glyph::Home}, {"users", Glyph::Users},
    {"people", Glyph::Users}, {"user", Glyph::User}, {"person", Glyph::User}, {"contact", Glyph::User},
    {"mail", Glyph::Mail}, {"envelope", Glyph::Mail}, {"inbox", Glyph::Mail}, {"phone", Glyph::Phone},
    {"smartphone", Glyph::Phone}, {"calendar", Glyph::Calendar}, {"clock", Glyph::Clock},
    {"timer", Glyph::Clock}, {"hourglass", Glyph::Clock}, {"history", Glyph::Clock},
    {"search", Glyph::Search}, {"settings", Glyph::Settings}, {"cog", Glyph::Settings},
    {"gear", Glyph::Settings}, {"info", Glyph::Info}, {"help", Glyph::Info}, {"alert", Glyph::Alert},
    {"warning", Glyph::Alert}, {"trending-up", Glyph::TrendUp}, {"trending-down", Glyph::TrendDown},
    {"download", Glyph::Download}, {"upload", Glyph::Upload}, {"arrow-up", Glyph::Up},
    {"chevron-up", Glyph::Up}, {"arrow-down", Glyph::Down}, {"chevron-down", Glyph::Down},
    {"arrow-left", Glyph::Left}, {"chevron-left", Glyph::Left}, {"arrow-right", Glyph::Right},
    {"chevron-right", Glyph::Right}, {"external", Glyph::Right}, {"dollar", Glyph::Dollar},
    {"coins", Glyph::Dollar}, {"banknote", Glyph::Dollar}, {"piggy", Glyph::Dollar},
    {"credit-card", Glyph::CreditCard}, {"wallet", Glyph::CreditCard}, {"cart", Glyph::Cart},
    {"shopping", Glyph::Cart}, {"store", Glyph::Cart}, {"map", Glyph::Pin}, {"pin", Glyph::Pin},
    {"location", Glyph::Pin}, {"navigation", Glyph::Pin}, {"globe", Glyph::Globe},
    {"earth", Glyph::Globe}, {"plane", Glyph::Globe}, {"languages", Glyph::Globe},
    {"zap", Glyph::Bolt}, {"bolt", Glyph::Bolt}, {"battery", Glyph::Bolt}, {"bell", Glyph::Bell},
    {"lock", Glyph::Lock}, {"key", Glyph::Lock}, {"shield", Glyph::Shield},
    {"pie", Glyph::PieChart}, {"chart-line", Glyph::LineChart}, {"line-chart", Glyph::LineChart},
    {"activity", Glyph::LineChart}, {"chart", Glyph::BarChart}, {"gauge", Glyph::BarChart},
    {"file", Glyph::File}, {"book", Glyph::File}, {"newspaper", Glyph::File},
    {"clipboard", Glyph::File}, {"sun", Glyph::Sun}, {"cloud", Glyph::Cloud},
    {"rocket", Glyph::Rocket}, {"trash", Glyph::Trash}, {"pencil", Glyph::Edit},
    {"edit", Glyph::Edit}, {"pen", Glyph::Edit}, {"image", Glyph::Image}, {"camera", Glyph::Image},
    {"photo", Glyph::Image}, {"message", Glyph::Message}, {"chat", Glyph::Message},
    {"eye", Glyph::Eye}, {"play", Glyph::Play}, {"video", Glyph::Play}, {"award", Glyph::Award},
    {"trophy", Glyph::Award}, {"medal", Glyph::Award}, {"badge", Glyph::Award},
    {"briefcase", Glyph::Briefcase}, {"building", Glyph::Briefcase}, {"package", Glyph::Package},
    {"box", Glyph::Package}, {"truck", Glyph::Package}, {"flag", Glyph::Flag},
    {"target", Glyph::Target}, {"goal", Glyph::Target}, {"percent", Glyph::Percent},
    {"code", Glyph::Code}, {"terminal", Glyph::Code}, {"x", Glyph::X},
};

// Topical fallbacks for the official `category` prop
const std::pair<const char*, Glyph> kCategories[] = {
    {"finance", Glyph::Dollar}, {"money", Glyph::Dollar}, {"chart", Glyph::BarChart},
    {"data", Glyph::BarChart}, {"security", Glyph::Lock}, {"travel", Glyph::Globe},
    {"people", Glyph::Users}, {"time", Glyph::Clock}, {"communication", Glyph::Mail},
    {"weather", Glyph::Sun}, {"shopping", Glyph::Cart}, {"commerce", Glyph::Cart},
    {"health", Glyph::Heart}, {"media", Glyph::Image}, {"location", Glyph::Pin},
    {"business", Glyph::Briefcase}, {"development", Glyph::Code}, {"status", Glyph::Info},
};

Glyph resolveGlyph(const std::string& name, const std::string& category) {
    std::string n = name;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto& kv : kNames) {
        std::string key = kv.first;
        bool hit = (key == "x") ? (n == "x") : (n.find(key) != std::string::npos);
        if (hit) return kv.second;
    }
    for (const auto& kv : kCategories) {
        if (category.find(kv.first) != std::string::npos) return kv.second;
    }
    return Glyph::Letter;
}

} // namespace

void drawIcon(Canvas& canvas, const std::string& name, const std::string& category,
              float cx, float cy, float size, Color col, float d) {
    const float u = size / 16.0f;
    const float ox = cx - size * 0.5f, oy = cy - size * 0.5f;
    const float th = std::max(1.0f, 1.6f * u);
    auto X = [&](float gx) { return ox + gx * u; };
    auto Y = [&](float gy) { return oy + gy * u; };
    auto line = [&](float x0, float y0, float x1, float y1, float t = 0.0f) {
        canvas.drawLine(X(x0), Y(y0), X(x1), Y(y1), t > 0.0f ? t * u : th, col, d);
    };
    auto poly = [&](std::initializer_list<std::pair<float, float>> pts, bool closed) {
        const std::pair<float, float>* prev = nullptr;
        for (const auto& p : pts) {
            if (prev) line(prev->first, prev->second, p.first, p.second);
            prev = &p;
        }
        if (closed && pts.size() > 2) line(prev->first, prev->second, pts.begin()->first, pts.begin()->second);
    };
    auto tri = [&](float x0, float y0, float x1, float y1, float x2, float y2) {
        canvas.drawTriangle(X(x0), Y(y0), X(x1), Y(y1), X(x2), Y(y2), col, d);
    };
    auto dot = [&](float gx, float gy, float r) { canvas.drawCircle(X(gx), Y(gy), r * u, col, d); };
    auto rect = [&](float gx, float gy, float w, float h) { canvas.drawRect(X(gx), Y(gy), w * u, h * u, col, d); };
    auto box = [&](float gx, float gy, float w, float h) { canvas.drawRectOutline(X(gx), Y(gy), w * u, h * u, th, col, d); };
    auto ellipse = [&](float gx, float gy, float rx, float ry, float a0 = 0.0f, float a1 = 2.0f * PI_F) {
        const int steps = 16;
        for (int i = 0; i < steps; ++i) {
            float b0 = a0 + (a1 - a0) * static_cast<float>(i) / steps, b1 = a0 + (a1 - a0) * static_cast<float>(i + 1) / steps;
            line(gx + std::cos(b0) * rx, gy + std::sin(b0) * ry, gx + std::cos(b1) * rx, gy + std::sin(b1) * ry);
        }
    };
    auto ring = [&](float r) { ellipse(8.0f, 8.0f, r, r); };
    auto glyphText = [&](const std::string& s) {
        float sc = 0.5f * (size * 0.85f) / std::max(1.0f, canvas.measureTextHeight(0.5f));
        canvas.drawText(cx - canvas.measureTextWidth(s, sc) * 0.5f, cy - canvas.measureTextHeight(sc) * 0.5f, sc, col, s, d);
        canvas.drawText(cx - canvas.measureTextWidth(s, sc) * 0.5f + std::max(0.5f, u * 0.5f),
                        cy - canvas.measureTextHeight(sc) * 0.5f, sc, col, s, d);
    };
    // "circle-check", "check-circle" and friends get a ring around the glyph
    bool ringed = name.find("circle") != std::string::npos;
    bool chevron = name.find("chevron") != std::string::npos;
    float shift = chevron ? 0.0f : 2.0f; // arrow heads sit at the end of the shaft

    switch (resolveGlyph(name, category)) {
        case Glyph::Check:
            if (ringed) { ring(7.0f); poly({{5, 8.3f}, {7.2f, 10.5f}, {11, 6}}, false); }
            else poly({{2.5f, 8.5f}, {6.5f, 12.5f}, {13.5f, 4}}, false);
            break;
        case Glyph::X:
            if (ringed) { ring(7.0f); line(5.5f, 5.5f, 10.5f, 10.5f); line(10.5f, 5.5f, 5.5f, 10.5f); }
            else { line(3.5f, 3.5f, 12.5f, 12.5f); line(12.5f, 3.5f, 3.5f, 12.5f); }
            break;
        case Glyph::Plus: line(8, 2.5f, 8, 13.5f); line(2.5f, 8, 13.5f, 8); if (ringed) ring(7.0f); break;
        case Glyph::Minus: line(2.5f, 8, 13.5f, 8); if (ringed) ring(7.0f); break;
        case Glyph::Star:
            for (int i = 0; i < 5; ++i) { // five spikes around a pentagon core
                float a = -PI_F * 0.5f + 2.0f * PI_F * static_cast<float>(i) / 5.0f;
                float b = a + PI_F / 5.0f, c = a - PI_F / 5.0f;
                tri(8 + std::cos(a) * 7.5f, 8.6f + std::sin(a) * 7.5f, 8 + std::cos(b) * 3.0f, 8.6f + std::sin(b) * 3.0f,
                    8 + std::cos(c) * 3.0f, 8.6f + std::sin(c) * 3.0f);
                tri(8, 8.6f, 8 + std::cos(b) * 3.1f, 8.6f + std::sin(b) * 3.1f, 8 + std::cos(c) * 3.1f, 8.6f + std::sin(c) * 3.1f);
            }
            break;
        case Glyph::Heart: dot(5.2f, 6.2f, 3.2f); dot(10.8f, 6.2f, 3.2f); tri(2.1f, 7.2f, 13.9f, 7.2f, 8, 14); break;
        case Glyph::Home: tri(1.5f, 8, 8, 1.8f, 14.5f, 8); rect(3.5f, 7.5f, 9, 6.5f); break;
        case Glyph::User: dot(8, 5, 3.2f); canvas.drawRoundedRect(X(2.5f), Y(9.5f), 11 * u, 5.5f * u, 2.5f * u, col, d); break;
        case Glyph::Users:
            dot(5.5f, 5.5f, 2.6f); canvas.drawRoundedRect(X(1), Y(9.5f), 9 * u, 5 * u, 2 * u, col, d);
            dot(11.5f, 4.5f, 2.2f); canvas.drawRoundedRect(X(10.5f), Y(8), 4.5f * u, 4.5f * u, 1.5f * u, col, d);
            break;
        case Glyph::Mail: box(1.5f, 3.5f, 13, 9); poly({{1.5f, 3.5f}, {8, 9}, {14.5f, 3.5f}}, false); break;
        case Glyph::Phone: box(4.5f, 1.5f, 7, 13); dot(8, 12, 0.9f); break;
        case Glyph::Calendar:
            box(2, 3.5f, 12, 11); rect(2, 3.5f, 12, 3); rect(4.5f, 1.5f, 1.5f, 3); rect(10, 1.5f, 1.5f, 3);
            break;
        case Glyph::Clock: ring(6.5f); line(8, 8, 8, 4); line(8, 8, 11, 9.5f); break;
        case Glyph::Search: ellipse(6.8f, 6.8f, 4.6f, 4.6f); line(10.2f, 10.2f, 14, 14, 2.4f); break;
        case Glyph::Settings:
            ellipse(8, 8, 3.6f, 3.6f);
            for (int i = 0; i < 8; ++i) {
                float a = PI_F * 0.25f * static_cast<float>(i);
                line(8 + std::cos(a) * 4.6f, 8 + std::sin(a) * 4.6f, 8 + std::cos(a) * 6.8f, 8 + std::sin(a) * 6.8f, 2.4f);
            }
            break;
        case Glyph::Info: ring(7.0f); dot(8, 4.8f, 1.1f); line(8, 7.2f, 8, 11.8f); break;
        case Glyph::Alert: poly({{8, 1.5f}, {15, 14}, {1, 14}}, true); line(8, 5.5f, 8, 10); dot(8, 12, 0.9f); break;
        // Arrows have a shaft; chevrons are just the point
        case Glyph::Up: if (!chevron) line(8, 14, 8, 3); poly({{3.5f, 9.5f - shift}, {8, 4.5f - shift}, {12.5f, 9.5f - shift}}, false); break;
        case Glyph::Down: if (!chevron) line(8, 2, 8, 13); poly({{3.5f, 6.5f + shift}, {8, 11.5f + shift}, {12.5f, 6.5f + shift}}, false); break;
        case Glyph::Left: if (!chevron) line(14, 8, 3, 8); poly({{9.5f - shift, 3.5f}, {4.5f - shift, 8}, {9.5f - shift, 12.5f}}, false); break;
        case Glyph::Right: if (!chevron) line(2, 8, 13, 8); poly({{6.5f + shift, 3.5f}, {11.5f + shift, 8}, {6.5f + shift, 12.5f}}, false); break;
        case Glyph::TrendUp: poly({{1, 12.5f}, {6, 7.5f}, {9, 10.5f}, {14.5f, 4.5f}}, false); poly({{10.5f, 4.5f}, {14.5f, 4.5f}, {14.5f, 8.5f}}, false); break;
        case Glyph::TrendDown: poly({{1, 3.5f}, {6, 8.5f}, {9, 5.5f}, {14.5f, 11.5f}}, false); poly({{10.5f, 11.5f}, {14.5f, 11.5f}, {14.5f, 7.5f}}, false); break;
        case Glyph::Dollar: glyphText("$"); break;
        case Glyph::Percent: glyphText("%"); break;
        case Glyph::CreditCard: box(1, 3.5f, 14, 9.5f); rect(1, 6, 14, 2); rect(3, 10, 4, 1.2f); break;
        case Glyph::Cart:
            poly({{1, 2.5f}, {3.5f, 2.5f}, {5.2f, 10}, {12.5f, 10}, {14.5f, 4.5f}, {4.2f, 4.5f}}, false);
            dot(6, 13, 1.3f); dot(12, 13, 1.3f);
            break;
        case Glyph::Pin: dot(8, 6.2f, 4.6f); tri(3.8f, 8.2f, 12.2f, 8.2f, 8, 15); break;
        case Glyph::Globe: ring(6.8f); ellipse(8, 8, 3, 6.8f); line(1.2f, 8, 14.8f, 8); break;
        case Glyph::Bolt: tri(9.5f, 1, 3, 9.5f, 8.5f, 9.5f); tri(7.5f, 6.5f, 13, 6.5f, 6.5f, 15); break;
        case Glyph::Bell:
            canvas.drawRoundedRect(X(3.5f), Y(2.5f), 9 * u, 9.5f * u, 4 * u, col, d);
            rect(2, 10.5f, 12, 1.8f); dot(8, 13.8f, 1.4f);
            break;
        case Glyph::Lock: ellipse(8, 7.5f, 3.5f, 4.5f, PI_F, 2.0f * PI_F); rect(2.5f, 7.2f, 11, 7.5f); break;
        case Glyph::Shield: poly({{8, 1.2f}, {14, 3.5f}, {13.2f, 9.5f}, {8, 14.8f}, {2.8f, 9.5f}, {2, 3.5f}}, true); break;
        case Glyph::BarChart: rect(2.5f, 9, 2.8f, 5); rect(6.6f, 4, 2.8f, 10); rect(10.7f, 7, 2.8f, 7); line(1, 14.5f, 15, 14.5f, 1.2f); break;
        case Glyph::LineChart: poly({{1, 9}, {4.5f, 9}, {6.8f, 3}, {9.5f, 13.5f}, {11.5f, 7.5f}, {15, 7.5f}}, false); break;
        case Glyph::PieChart:
            ring(6.5f);
            canvas.drawPieSlice(X(8), Y(8), 6.5f * u, -PI_F * 0.5f, PI_F * 0.15f, col, d);
            break;
        case Glyph::File:
            poly({{3, 1.5f}, {10, 1.5f}, {13, 4.5f}, {13, 14.5f}, {3, 14.5f}}, true);
            line(5.5f, 7, 10.5f, 7, 1.2f); line(5.5f, 9.5f, 10.5f, 9.5f, 1.2f); line(5.5f, 12, 9, 12, 1.2f);
            break;
        case Glyph::Sun:
            dot(8, 8, 3.2f);
            for (int i = 0; i < 8; ++i) {
                float a = PI_F * 0.25f * static_cast<float>(i);
                line(8 + std::cos(a) * 5, 8 + std::sin(a) * 5, 8 + std::cos(a) * 7, 8 + std::sin(a) * 7);
            }
            break;
        case Glyph::Cloud: dot(5.5f, 9.5f, 3); dot(9.5f, 7.5f, 3.8f); dot(12.2f, 10.5f, 2.5f); rect(5.5f, 9.5f, 6.7f, 3.5f); break;
        case Glyph::Rocket:
            tri(8, 0.8f, 5.2f, 5.5f, 10.8f, 5.5f); rect(5.2f, 5.5f, 5.6f, 6.5f);
            tri(5.2f, 8, 2.5f, 12.5f, 5.2f, 12); tri(10.8f, 8, 13.5f, 12.5f, 10.8f, 12); tri(6.5f, 12, 9.5f, 12, 8, 15.5f);
            break;
        case Glyph::Trash: rect(2.5f, 3, 11, 1.6f); rect(6, 1.3f, 4, 1.7f); box(4, 5.5f, 8, 9); line(6.7f, 7.5f, 6.7f, 12.5f, 1.2f); line(9.3f, 7.5f, 9.3f, 12.5f, 1.2f); break;
        case Glyph::Edit: line(3.5f, 12.5f, 12, 4, 3); tri(2, 14, 2.6f, 11, 5, 13.4f); break;
        case Glyph::Download: line(8, 1.5f, 8, 10); poly({{4.5f, 6.5f}, {8, 10}, {11.5f, 6.5f}}, false); poly({{2, 11}, {2, 14}, {14, 14}, {14, 11}}, false); break;
        case Glyph::Upload: line(8, 10.5f, 8, 2); poly({{4.5f, 5.5f}, {8, 2}, {11.5f, 5.5f}}, false); poly({{2, 11}, {2, 14}, {14, 14}, {14, 11}}, false); break;
        case Glyph::Image: box(1.5f, 2.5f, 13, 11); dot(5.2f, 5.8f, 1.4f); tri(2.5f, 12.5f, 7, 7, 10, 12.5f); tri(7.5f, 12.5f, 10.5f, 8.5f, 13.5f, 12.5f); break;
        case Glyph::Message: canvas.drawRoundedRect(X(1.5f), Y(2), 13 * u, 9.5f * u, 2.5f * u, col, d); tri(3.5f, 11, 7.5f, 11, 3.5f, 14.5f); break;
        case Glyph::Eye: ellipse(8, 8, 7, 4.2f); dot(8, 8, 2.3f); break;
        case Glyph::Play: tri(4, 2, 4, 14, 13.5f, 8); break;
        case Glyph::Award: ellipse(8, 6, 4.5f, 4.5f); dot(8, 6, 2); tri(5, 9.5f, 3.5f, 15, 7.5f, 11); tri(11, 9.5f, 12.5f, 15, 8.5f, 11); break;
        case Glyph::Briefcase: rect(1.5f, 5, 13, 9); box(5.5f, 2, 5, 3); break;
        case Glyph::Package: box(2, 3, 12, 11); line(2, 6.5f, 14, 6.5f); line(8, 3, 8, 6.5f); break;
        case Glyph::Flag: line(3, 1.5f, 3, 15); tri(3, 2, 13.5f, 5, 3, 9); break;
        case Glyph::Target: ring(6.8f); ellipse(8, 8, 3.8f, 3.8f); dot(8, 8, 1.3f); break;
        case Glyph::Code: poly({{5.5f, 3.5f}, {1.5f, 8}, {5.5f, 12.5f}}, false); poly({{10.5f, 3.5f}, {14.5f, 8}, {10.5f, 12.5f}}, false); break;
        case Glyph::Letter: {
            ring(7.0f);
            std::string initial = name.empty() ? "?" : std::string(1, static_cast<char>(std::toupper(static_cast<unsigned char>(name[0]))));
            float sc = 0.5f * (size * 0.6f) / std::max(1.0f, canvas.measureTextHeight(0.5f));
            canvas.drawText(cx - canvas.measureTextWidth(initial, sc) * 0.5f, cy - canvas.measureTextHeight(sc) * 0.5f, sc, col, initial, d);
            break;
        }
    }
}

} // namespace detail
} // namespace openui3ds
