#pragma once

#include "openui3ds/theme.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>

namespace openui3ds {

enum class ScreenTarget : uint8_t {
    TopLeft,
    TopRight,
    Bottom
};

struct Rect {
    float x = 0;
    float y = 0;
    float w = 0;
    float h = 0;

    bool contains(float px, float py) const {
        return px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

// Hardware-agnostic input snapshot (populated by libctru HID on 3DS or SDL2 on desktop)
struct InputState {
    uint32_t keysDown = 0;
    uint32_t keysHeld = 0;
    float circleY = 0.0f; // -1.0 .. 1.0
    bool touchDown = false;
    bool touchHeld = false;
    bool touchUp = false;
    float touchX = 0.0f;
    float touchY = 0.0f;
    float slider3D = 0.0f; // 0.0 .. 1.0 from osGet3DSliderState()
    bool quitRequested = false;

    static constexpr uint32_t BTN_A      = 1u << 0;
    static constexpr uint32_t BTN_B      = 1u << 1;
    static constexpr uint32_t BTN_X      = 1u << 2;
    static constexpr uint32_t BTN_Y      = 1u << 3;
    static constexpr uint32_t BTN_UP     = 1u << 4;
    static constexpr uint32_t BTN_DOWN   = 1u << 5;
    static constexpr uint32_t BTN_LEFT   = 1u << 6;
    static constexpr uint32_t BTN_RIGHT  = 1u << 7;
    static constexpr uint32_t BTN_L      = 1u << 8;
    static constexpr uint32_t BTN_R      = 1u << 9;
    static constexpr uint32_t BTN_START  = 1u << 10;
    static constexpr uint32_t BTN_SELECT = 1u << 11;
};

// Text widths by (string, scale), for canvases where measuring is slow (Citro2D re-parses the
// string every time). Layout measures the same labels many times a frame. Bounded: it starts
// over once it holds MAX_ENTRIES strings.
class TextWidthCache {
public:
    static constexpr size_t MAX_ENTRIES = 512;

    template <typename Measure>
    float get(const std::string& text, float scale, Measure&& measure) {
        uint32_t scaleBits = 0;
        std::memcpy(&scaleBits, &scale, sizeof(scaleBits));
        std::string key;
        key.reserve(text.size() + sizeof(scaleBits));
        key.append(reinterpret_cast<const char*>(&scaleBits), sizeof(scaleBits));
        key += text;
        auto it = widths_.find(key);
        if (it != widths_.end()) return it->second;
        if (widths_.size() >= MAX_ENTRIES) widths_.clear();
        float w = measure(text, scale);
        widths_.emplace(std::move(key), w);
        return w;
    }

private:
    std::unordered_map<std::string, float> widths_;
};

// Abstract 2D + Stereoscopic 3D drawing canvas implemented by Citro2D (3DS) and SDL2 (desktop simulator)
class Canvas {
public:
    virtual ~Canvas() = default;

    virtual bool init() = 0;
    virtual void shutdown() = 0;

    virtual void pollInput(InputState& out) = 0;

    virtual void beginFrame() = 0;
    virtual void beginScreen(ScreenTarget target, Color clearColor) = 0;
    virtual void endFrame() = 0;

    // Stereoscopic 3D horizontal parallax shift for current eye pass (0 on bottom screen)
    void setParallaxScale(float eyeSignAndSlider) { parallaxScale_ = eyeSignAndSlider; }

    // Subtle gyroscope/accelerometer tilt parallax on Top Screen (shifts depth > 0 layers)
    void setTiltOffset(float tx, float ty) { tiltX_ = tx; tiltY_ = ty; }

    // Drawing primitives (depth shifts x by parallaxScale_ * depth on Top screen!)
    virtual void drawRect(float x, float y, float w, float h, Color color, float depth = 0.0f) = 0;
    virtual void drawRectOutline(float x, float y, float w, float h, float thickness, Color color, float depth = 0.0f) = 0;
    virtual void drawLine(float x1, float y1, float x2, float y2, float thickness, Color color, float depth = 0.0f) = 0;
    virtual void drawCircle(float cx, float cy, float radius, Color color, float depth = 0.0f) = 0;
    virtual void drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color color, float depth = 0.0f) = 0;

    // Rounded rect helper built on primitives
    virtual void drawRoundedRect(float x, float y, float w, float h, float radius, Color color, float depth = 0.0f);

    // Pie slice helper built on triangle fan
    void drawPieSlice(float cx, float cy, float radius, float startAngleRad, float endAngleRad, Color color, float depth = 0.0f);

    // Text measurement & rendering (scale: 0.40 = caption, 0.48 = body, 0.62 = heading)
    virtual float measureTextWidth(const std::string& text, float scale) = 0;
    virtual float measureTextHeight(float scale) = 0;
    virtual void drawText(float x, float y, float scale, Color color, const std::string& text, float depth = 0.0f) = 0;

    // Textures for decoded images (RGBA8, rows top to bottom). createTexture returns 0 when the
    // backend can't make one. drawTexture stretches the whole texture into the given rectangle.
    virtual uint32_t createTexture(const uint8_t* /*rgba*/, int /*w*/, int /*h*/) { return 0; }
    virtual void destroyTexture(uint32_t /*tex*/) {}
    virtual void drawTexture(uint32_t /*tex*/, float /*x*/, float /*y*/, float /*w*/, float /*h*/, float /*depth*/ = 0.0f) {}

    // Clipping region
    virtual void setClip(const Rect& r) = 0;
    virtual void clearClip() = 0;

    // Native text input (3DS swkbd on hardware, console/inline prompt on desktop)
    virtual bool openKeyboard(const std::string& hint, const std::string& initial, std::string& outText) = 0;

    // Monotonic clock in milliseconds
    virtual uint64_t nowMs() const = 0;

protected:
    float parallaxScale_ = 0.0f;
    float tiltX_ = 0.0f;
    float tiltY_ = 0.0f;

    float shiftX(float x, float depth) const {
        return x + (parallaxScale_ + tiltX_) * depth;
    }

    float shiftY(float y, float depth) const {
        return y + tiltY_ * depth;
    }
};

} // namespace openui3ds
