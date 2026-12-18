#pragma once

#include "openui3ds/canvas.hpp"

#ifndef __3DS__
#include <SDL.h>
#include <string>
#include <unordered_map>

namespace openui3ds {

// Desktop Nintendo 3DS Dual-Screen Simulator Canvas using SDL2.
// Renders exact 400x240 Top Screen + 320x240 Bottom Screen at 2x scale so developers
// can build, test, and record demos on macOS/Linux without needing physical hardware.
class SDL2Canvas : public Canvas {
public:
    explicit SDL2Canvas(int scale = 2);
    ~SDL2Canvas() override;

    bool init() override;
    void shutdown() override;

    void pollInput(InputState& out) override;

    void beginFrame() override;
    void beginScreen(ScreenTarget target, Color clearColor) override;
    void endFrame() override;

    void drawRect(float x, float y, float w, float h, Color color, float depth = 0.0f) override;
    void drawRectOutline(float x, float y, float w, float h, float thickness, Color color, float depth = 0.0f) override;
    void drawLine(float x1, float y1, float x2, float y2, float thickness, Color color, float depth = 0.0f) override;
    void drawCircle(float cx, float cy, float radius, Color color, float depth = 0.0f) override;
    void drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color color, float depth = 0.0f) override;

    float measureTextWidth(const std::string& text, float scale) override;
    float measureTextHeight(float scale) override;
    void drawText(float x, float y, float scale, Color color, const std::string& text, float depth = 0.0f) override;

    uint32_t createTexture(const uint8_t* rgba, int w, int h) override;
    void destroyTexture(uint32_t tex) override;
    void drawTexture(uint32_t tex, float x, float y, float w, float h, float depth = 0.0f) override;

    void setClip(const Rect& r) override;
    void clearClip() override;

    bool openKeyboard(const std::string& hint, const std::string& initial, std::string& outText) override;
    uint64_t nowMs() const override;

    // Optional headless PNG/BMP screenshot export for automated visual verification
    bool saveScreenshotBMP(const std::string& path);
    // Save the next composed frame (both screens) to a BMP before it is presented.
    void requestScreenshot(const std::string& path) { pendingShot_ = path; }
    bool screenshotPending() const { return !pendingShot_.empty(); }

private:
    std::string pendingShot_;
    int scale_ = 2;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* topLeftTex_ = nullptr;
    SDL_Texture* topRightTex_ = nullptr;
    SDL_Texture* bottomTex_ = nullptr;
    ScreenTarget activeTarget_ = ScreenTarget::TopLeft;
    bool initialized_ = false;
    float simSlider3D_ = 0.0f;
    bool prevMouseDown_ = false;
    float lastTouchX_ = 0.0f;
    float lastTouchY_ = 0.0f;

    std::unordered_map<uint32_t, SDL_Texture*> textures_;
    uint32_t nextTextureId_ = 1;

    void drawGlyph5x7(float x, float y, float pixelSize, Color color, char c);
};

} // namespace openui3ds
#endif
