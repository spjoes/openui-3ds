#pragma once

#include <cstdint>
#include <string>

namespace openui3ds {

struct Color {
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
    uint8_t a = 255;

    constexpr uint32_t toC2D() const {
        // C2D_Color32(r, g, b, a) packs as ABGR in little-endian u32
        return (static_cast<uint32_t>(a) << 24) |
               (static_cast<uint32_t>(b) << 16) |
               (static_cast<uint32_t>(g) << 8) |
               static_cast<uint32_t>(r);
    }

    constexpr Color withAlpha(uint8_t alpha) const {
        return {r, g, b, alpha};
    }
};

struct Theme {
    // Deep slate + Nintendo cobalt/coral accent palette optimized for 3DS LCDs
    Color bgTop        = {14, 18, 28, 255};
    Color bgBottom     = {18, 22, 34, 255};
    Color surface      = {26, 33, 49, 255};
    Color surfaceAlt   = {34, 43, 64, 255};
    Color border       = {54, 68, 96, 255};
    Color focusRing    = {56, 189, 248, 255}; // Bright sky cyan focus highlight

    Color textPrimary  = {241, 245, 249, 255};
    Color textSecondary= {160, 174, 196, 255};
    Color textMuted    = {108, 122, 146, 255};

    Color primary      = {59, 130, 246, 255}; // Vibrant cobalt blue
    Color primaryHover = {96, 165, 250, 255};
    Color secondary    = {51, 65, 85, 255};
    Color danger       = {239, 68, 68, 255};
    Color success      = {34, 197, 94, 255};
    Color warning      = {245, 158, 11, 255};
    Color info         = {56, 189, 248, 255};
    Color purple       = {168, 85, 247, 255};

    // Chart palette (high contrast for 400x240 stereoscopic 3D)
    Color chartColors[6] = {
        {56, 189, 248, 255}, // Cyan
        {168, 85, 247, 255}, // Purple
        {34, 197, 94, 255},  // Emerald
        {245, 158, 11, 255}, // Amber
        {244, 63, 94, 255},  // Rose
        {99, 102, 241, 255}  // Indigo
    };

    // Stereoscopic 3D depth levels (multiplied by 3DS slider 0.0..1.0)
    float depthBg       = -1.5f;
    float depthCard     =  0.5f;
    float depthElevated =  2.0f;
    float depthChart    =  3.5f;
    float depthFocus    =  4.5f;

    Color tagColor(const std::string& name) const {
        if (name == "green" || name == "success") return success;
        if (name == "red" || name == "danger" || name == "error") return danger;
        if (name == "amber" || name == "yellow" || name == "warning") return warning;
        if (name == "blue" || name == "info") return info;
        if (name == "purple") return purple;
        return {100, 116, 139, 255};
    }
};

// Nintendo 3DS native screen dimensions
constexpr int TOP_SCREEN_W    = 400;
constexpr int TOP_SCREEN_H    = 240;
constexpr int BOTTOM_SCREEN_W = 320;
constexpr int BOTTOM_SCREEN_H = 240;

} // namespace openui3ds
