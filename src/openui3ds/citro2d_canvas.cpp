#include "openui3ds/citro2d_canvas.hpp"

#ifdef __3DS__
#include <algorithm>
#include <cmath>
#include <cstring>

namespace openui3ds {

Citro2DCanvas::~Citro2DCanvas() {
    shutdown();
}

bool Citro2DCanvas::init() {
    if (initialized_) return true;

    gfxInitDefault();
    gfxSet3D(true); // Enable hardware stereoscopic 3D on the Top Screen

    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE)) return false;
    if (!C2D_Init(C2D_DEFAULT_MAX_OBJECTS)) {
        C3D_Fini();
        return false;
    }
    C2D_Prepare();

    topLeft_  = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    topRight_ = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    bottom_   = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    dynamicBuf_ = C2D_TextBufNew(8192);
    initialized_ = (topLeft_ && topRight_ && bottom_ && dynamicBuf_);
    return initialized_;
}

void Citro2DCanvas::shutdown() {
    if (!initialized_) return;
    if (dynamicBuf_) {
        C2D_TextBufDelete(dynamicBuf_);
        dynamicBuf_ = nullptr;
    }
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    initialized_ = false;
}

void Citro2DCanvas::pollInput(InputState& out) {
    out = InputState{};
    if (!aptMainLoop()) {
        out.quitRequested = true;
        return;
    }

    hidScanInput();
    u32 kDown = hidKeysDown();
    u32 kHeld = hidKeysHeld();

    auto mapKeys = [](u32 k) -> uint32_t {
        uint32_t m = 0;
        if (k & KEY_A)      m |= InputState::BTN_A;
        if (k & KEY_B)      m |= InputState::BTN_B;
        if (k & KEY_X)      m |= InputState::BTN_X;
        if (k & KEY_Y)      m |= InputState::BTN_Y;
        if (k & KEY_DUP)    m |= InputState::BTN_UP;
        if (k & KEY_DDOWN)  m |= InputState::BTN_DOWN;
        if (k & KEY_DLEFT)  m |= InputState::BTN_LEFT;
        if (k & KEY_DRIGHT) m |= InputState::BTN_RIGHT;
        if (k & KEY_L)      m |= InputState::BTN_L;
        if (k & KEY_R)      m |= InputState::BTN_R;
        if (k & KEY_START)  m |= InputState::BTN_START;
        if (k & KEY_SELECT) m |= InputState::BTN_SELECT;
        return m;
    };

    out.keysDown = mapKeys(kDown);
    out.keysHeld = mapKeys(kHeld);

    circlePosition cpos;
    hidCircleRead(&cpos);
    out.circleX = std::clamp(static_cast<float>(cpos.dx) / 156.0f, -1.0f, 1.0f);
    out.circleY = std::clamp(static_cast<float>(cpos.dy) / 156.0f, -1.0f, 1.0f);
    if (std::fabs(out.circleX) < 0.15f) out.circleX = 0.0f;
    if (std::fabs(out.circleY) < 0.15f) out.circleY = 0.0f;

    touchPosition tpos;
    hidTouchRead(&tpos);
    bool held = (kHeld & KEY_TOUCH) != 0;
    out.touchHeld = held;
    out.touchDown = (kDown & KEY_TOUCH) != 0;
    out.touchUp   = prevTouchHeld_ && !held;
    if (held) {
        lastTouchX_ = static_cast<float>(tpos.px);
        lastTouchY_ = static_cast<float>(tpos.py);
    }
    out.touchX = lastTouchX_;
    out.touchY = lastTouchY_;
    prevTouchHeld_ = held;

    out.slider3D = osGet3DSliderState();
}

void Citro2DCanvas::beginFrame() {
    C2D_TextBufClear(dynamicBuf_);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
}

void Citro2DCanvas::beginScreen(ScreenTarget target, Color clearColor) {
    activeTarget_ = target;
    C3D_RenderTarget* rt = (target == ScreenTarget::TopLeft)  ? topLeft_
                         : (target == ScreenTarget::TopRight) ? topRight_
                                                              : bottom_;
    C2D_TargetClear(rt, clearColor.toC2D());
    C2D_SceneBegin(rt);
    clearClip();
}

void Citro2DCanvas::endFrame() {
    C3D_FrameEnd(0);
}

void Citro2DCanvas::drawRect(float x, float y, float w, float h, Color color, float depth) {
    C2D_DrawRectSolid(shiftX(x, depth), shiftY(y, depth), 0.5f, w, h, color.toC2D());
}

void Citro2DCanvas::drawRectOutline(float x, float y, float w, float h, float thickness, Color color, float depth) {
    float sx = shiftX(x, depth);
    float sy = shiftY(y, depth);
    u32 c = color.toC2D();
    C2D_DrawRectSolid(sx, sy, 0.5f, w, thickness, c);
    C2D_DrawRectSolid(sx, sy + h - thickness, 0.5f, w, thickness, c);
    C2D_DrawRectSolid(sx, sy, 0.5f, thickness, h, c);
    C2D_DrawRectSolid(sx + w - thickness, sy, 0.5f, thickness, h, c);
}

void Citro2DCanvas::drawLine(float x1, float y1, float x2, float y2, float thickness, Color color, float depth) {
    C2D_DrawLine(shiftX(x1, depth), shiftY(y1, depth), color.toC2D(),
                 shiftX(x2, depth), shiftY(y2, depth), color.toC2D(),
                 thickness, 0.5f);
}

void Citro2DCanvas::drawCircle(float cx, float cy, float radius, Color color, float depth) {
    C2D_DrawCircleSolid(shiftX(cx, depth), shiftY(cy, depth), 0.5f, radius, color.toC2D());
}

void Citro2DCanvas::drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color color, float depth) {
    u32 c = color.toC2D();
    C2D_DrawTriangle(shiftX(x0, depth), shiftY(y0, depth), c,
                     shiftX(x1, depth), shiftY(y1, depth), c,
                     shiftX(x2, depth), shiftY(y2, depth), c, 0.5f);
}

float Citro2DCanvas::measureTextWidth(const std::string& text, float scale) {
    if (text.empty()) return 0.0f;
    C2D_Text t;
    C2D_TextParse(&t, dynamicBuf_, text.c_str());
    float w = 0.0f, h = 0.0f;
    C2D_TextGetDimensions(&t, scale, scale, &w, &h);
    return w;
}

float Citro2DCanvas::measureTextHeight(float scale) {
    return 30.0f * scale;
}

void Citro2DCanvas::drawText(float x, float y, float scale, Color color, const std::string& text, float depth) {
    if (text.empty()) return;
    C2D_Text t;
    C2D_TextParse(&t, dynamicBuf_, text.c_str());
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, shiftX(x, depth), shiftY(y, depth), 0.5f, scale, scale, color.toC2D());
}

void Citro2DCanvas::setClip(const Rect& r) {
    // Note: 3DS GPU framebuffer is rotated 90 degrees CCW internally (240x400 / 240x320)
    int screenH = (activeTarget_ == ScreenTarget::Bottom) ? BOTTOM_SCREEN_H : TOP_SCREEN_H;
    int screenW = (activeTarget_ == ScreenTarget::Bottom) ? BOTTOM_SCREEN_W : TOP_SCREEN_W;
    u32 left   = static_cast<u32>(std::clamp<int>(static_cast<int>(r.x), 0, screenW));
    u32 right  = static_cast<u32>(std::clamp<int>(static_cast<int>(r.x + r.w), 0, screenW));
    u32 top    = static_cast<u32>(std::clamp<int>(static_cast<int>(r.y), 0, screenH));
    u32 bottom = static_cast<u32>(std::clamp<int>(static_cast<int>(r.y + r.h), 0, screenH));
    C3D_SetScissor(GPU_SCISSOR_NORMAL,
                   static_cast<u32>(screenH) - bottom,
                   left,
                   static_cast<u32>(screenH) - top,
                   right);
}

void Citro2DCanvas::clearClip() {
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}

bool Citro2DCanvas::openKeyboard(const std::string& hint, const std::string& initial, std::string& outText) {
    SwkbdState swkbd;
    char buf[256];
    std::memset(buf, 0, sizeof(buf));
    std::strncpy(buf, initial.c_str(), sizeof(buf) - 1);

    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, static_cast<int>(sizeof(buf) - 1));
    swkbdSetInitialText(&swkbd, buf);
    swkbdSetHintText(&swkbd, hint.c_str());
    swkbdSetButton(&swkbd, SWKBD_BUTTON_LEFT, "Cancel", false);
    swkbdSetButton(&swkbd, SWKBD_BUTTON_RIGHT, "OK", true);

    SwkbdButton btn = swkbdInputText(&swkbd, buf, sizeof(buf));
    if (btn == SWKBD_BUTTON_CONFIRM) {
        outText = std::string(buf);
        return true;
    }
    return false;
}

uint64_t Citro2DCanvas::nowMs() const {
    return osGetTime();
}

} // namespace openui3ds
#endif
