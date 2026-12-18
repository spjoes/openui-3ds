#pragma once

#include "openui3ds/canvas.hpp"

#ifdef __3DS__
#include <3ds.h>
#undef keysDown
#undef keysHeld
#include <citro2d.h>
#include <citro3d.h>

#include <unordered_map>

namespace openui3ds {

// Native Nintendo 3DS Canvas using libctru + Citro3D + Citro2D with hardware
// stereoscopic 3D dual-eye rendering and native swkbd software keyboard.
class Citro2DCanvas : public Canvas {
public:
    Citro2DCanvas() = default;
    ~Citro2DCanvas() override;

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

private:
    // Objects (quads) Citro2D can draw per frame. Indices are 16-bit, so 65536 vertices
    // (16384 quads) is the ceiling.
    static constexpr size_t MAX_OBJECTS = 16384;
    bool reserve(size_t objects);
    bool visible(float x, float y, float w, float h) const;
    Rect clip_{0.0f, 0.0f, 400.0f, 240.0f};
    size_t objectsThisFrame_ = 0;

    struct Texture {
        C3D_Tex tex;
        Tex3DS_SubTexture sub;
    };
    std::unordered_map<uint32_t, Texture*> textures_;
    uint32_t nextTextureId_ = 1;

    bool initialized_ = false;
    C3D_RenderTarget* topLeft_ = nullptr;
    C3D_RenderTarget* topRight_ = nullptr;
    C3D_RenderTarget* bottom_ = nullptr;
    C2D_TextBuf dynamicBuf_ = nullptr;
    C2D_TextBuf measureBuf_ = nullptr;
    TextWidthCache widthCache_;
    ScreenTarget activeTarget_ = ScreenTarget::TopLeft;
    bool prevTouchHeld_ = false;
    float lastTouchX_ = 0.0f;
    float lastTouchY_ = 0.0f;
};

} // namespace openui3ds
#endif
