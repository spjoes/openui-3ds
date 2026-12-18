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
    gfxSet3D(true);

    // Every texture or mode switch in Citro2D is a separate draw call in this buffer, and a
    // full buffer is a hard panic in libctru, so give long pages plenty of room.
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4)) return false;
    // Citro2D has one vertex buffer per frame, shared by both eyes and the bottom screen.
    // Each glyph is one object, so text-heavy pages in 3D outgrow the 4096 default.
    if (!C2D_Init(MAX_OBJECTS)) {
        C3D_Fini();
        return false;
    }
    C2D_Prepare();

    topLeft_  = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    topRight_ = C2D_CreateScreenTarget(GFX_TOP, GFX_RIGHT);
    bottom_   = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    dynamicBuf_ = C2D_TextBufNew(MAX_OBJECTS);
    measureBuf_ = C2D_TextBufNew(4096);
    initialized_ = (topLeft_ && topRight_ && bottom_ && dynamicBuf_ && measureBuf_);
    return initialized_;
}

void Citro2DCanvas::shutdown() {
    if (!initialized_) return;
    for (auto& kv : textures_) {
        C3D_TexDelete(&kv.second->tex);
        delete kv.second;
    }
    textures_.clear();
    if (dynamicBuf_) {
        C2D_TextBufDelete(dynamicBuf_);
        dynamicBuf_ = nullptr;
    }
    if (measureBuf_) {
        C2D_TextBufDelete(measureBuf_);
        measureBuf_ = nullptr;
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
    out.circleY = std::clamp(static_cast<float>(cpos.dy) / 156.0f, -1.0f, 1.0f);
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

// C2D_DrawText doesn't check for room in the vertex buffer: once it's full, glyphs are
// written past its end and corrupt the indices of things drawn earlier in the frame
// (letters vanishing from the headers). Count objects ourselves and skip what won't fit.
// The GPU command buffer has the same problem: libctru panics when it overflows, so stop
// drawing at 90% instead.
bool Citro2DCanvas::reserve(size_t objects) {
    if (objectsThisFrame_ + objects > MAX_OBJECTS) return false;
    if (C3D_GetCmdBufUsage() > 0.9f) return false;
    objectsThisFrame_ += objects;
    return true;
}

void Citro2DCanvas::beginFrame() {
    C2D_TextBufClear(dynamicBuf_);
    objectsThisFrame_ = 0;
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

// Long pages are laid out in full and scrolled, so most of what gets drawn is outside
// the clip rect. The scissor would hide it anyway; skipping it here saves the vertices
// and draw calls.
bool Citro2DCanvas::visible(float x, float y, float w, float h) const {
    const float m = 2.0f;
    return x + w >= clip_.x - m && x <= clip_.x + clip_.w + m &&
           y + h >= clip_.y - m && y <= clip_.y + clip_.h + m;
}

void Citro2DCanvas::drawRect(float x, float y, float w, float h, Color color, float depth) {
    float sx = shiftX(x, depth), sy = shiftY(y, depth);
    if (!visible(sx, sy, w, h) || !reserve(1)) return;
    C2D_DrawRectSolid(sx, sy, 0.5f, w, h, color.toC2D());
}

void Citro2DCanvas::drawRectOutline(float x, float y, float w, float h, float thickness, Color color, float depth) {
    float sx = shiftX(x, depth);
    float sy = shiftY(y, depth);
    if (!visible(sx, sy, w, h) || !reserve(4)) return;
    u32 c = color.toC2D();
    C2D_DrawRectSolid(sx, sy, 0.5f, w, thickness, c);
    C2D_DrawRectSolid(sx, sy + h - thickness, 0.5f, w, thickness, c);
    C2D_DrawRectSolid(sx, sy, 0.5f, thickness, h, c);
    C2D_DrawRectSolid(sx + w - thickness, sy, 0.5f, thickness, h, c);
}

void Citro2DCanvas::drawLine(float x1, float y1, float x2, float y2, float thickness, Color color, float depth) {
    float ax = shiftX(x1, depth), ay = shiftY(y1, depth), bx = shiftX(x2, depth), by = shiftY(y2, depth);
    float t = thickness;
    if (!visible(std::min(ax, bx) - t, std::min(ay, by) - t, std::fabs(bx - ax) + 2 * t, std::fabs(by - ay) + 2 * t) ||
        !reserve(1)) return;
    C2D_DrawLine(ax, ay, color.toC2D(), bx, by, color.toC2D(), thickness, 0.5f);
}

void Citro2DCanvas::drawCircle(float cx, float cy, float radius, Color color, float depth) {
    float sx = shiftX(cx, depth), sy = shiftY(cy, depth);
    if (!visible(sx - radius, sy - radius, 2 * radius, 2 * radius) || !reserve(1)) return;
    C2D_DrawCircleSolid(sx, sy, 0.5f, radius, color.toC2D());
}

void Citro2DCanvas::drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color color, float depth) {
    float ax = shiftX(x0, depth), ay = shiftY(y0, depth), bx = shiftX(x1, depth), by = shiftY(y1, depth);
    float cx = shiftX(x2, depth), cy = shiftY(y2, depth);
    float minX = std::min({ax, bx, cx}), minY = std::min({ay, by, cy});
    if (!visible(minX, minY, std::max({ax, bx, cx}) - minX, std::max({ay, by, cy}) - minY) || !reserve(1)) return;
    u32 c = color.toC2D();
    C2D_DrawTriangle(ax, ay, c, bx, by, c, cx, cy, c, 0.5f);
}

float Citro2DCanvas::measureTextWidth(const std::string& text, float scale) {
    if (text.empty()) return 0.0f;
    // Measuring happens many times per frame (layout, truncation), so it gets its own
    // buffer and never eats into the glyphs available for drawing, and results are cached.
    return widthCache_.get(text, scale, [this](const std::string& s, float sc) {
        C2D_TextBufClear(measureBuf_);
        C2D_Text t;
        C2D_TextParse(&t, measureBuf_, s.c_str());
        float w = 0.0f, h = 0.0f;
        C2D_TextGetDimensions(&t, sc, sc, &w, &h);
        return w;
    });
}

float Citro2DCanvas::measureTextHeight(float scale) {
    return 30.0f * scale;
}

void Citro2DCanvas::drawText(float x, float y, float scale, Color color, const std::string& text, float depth) {
    if (text.empty()) return;
    float sx = shiftX(x, depth), sy = shiftY(y, depth);
    // Only the line's height is checked; measuring the width would cost more than it saves.
    if (!visible(clip_.x, sy, 1.0f, 30.0f * scale)) return;
    C2D_Text t;
    C2D_TextParse(&t, dynamicBuf_, text.c_str());
    if (t.end <= t.begin || !reserve(t.end - t.begin)) return;
    C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, sx, sy, 0.5f, scale, scale, color.toC2D());
}

uint32_t Citro2DCanvas::createTexture(const uint8_t* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0 || w > 1024 || h > 1024) return 0;
    // GPU textures are power-of-two sized (min 8) and stored in 8x8 Morton-order tiles.
    auto pow2 = [](int v) { int p = 8; while (p < v) p <<= 1; return p; };
    int tw = pow2(w), th = pow2(h);
    auto* t = new Texture();
    if (!C3D_TexInit(&t->tex, static_cast<u16>(tw), static_cast<u16>(th), GPU_RGBA8)) {
        delete t;
        return 0;
    }
    C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    auto* dst = static_cast<u8*>(t->tex.data);
    std::memset(dst, 0, static_cast<size_t>(tw) * static_cast<size_t>(th) * 4u);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            u32 ux = static_cast<u32>(x), uy = static_cast<u32>(y);
            u32 tile = ((uy >> 3) * (static_cast<u32>(tw) >> 3) + (ux >> 3)) << 6;
            u32 morton = (ux & 1) | ((uy & 1) << 1) | ((ux & 2) << 1) | ((uy & 2) << 2) |
                         ((ux & 4) << 2) | ((uy & 4) << 3);
            const u8* s = rgba + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            u8* d = dst + static_cast<size_t>(tile + morton) * 4u;
            d[0] = s[3]; // GPU_RGBA8 is stored as ABGR bytes
            d[1] = s[2];
            d[2] = s[1];
            d[3] = s[0];
        }
    }
    C3D_TexFlush(&t->tex);
    t->sub.width = static_cast<u16>(w);
    t->sub.height = static_cast<u16>(h);
    t->sub.left = 0.0f;
    t->sub.top = 1.0f;
    t->sub.right = static_cast<float>(w) / static_cast<float>(tw);
    t->sub.bottom = 1.0f - static_cast<float>(h) / static_cast<float>(th);
    uint32_t id = nextTextureId_++;
    textures_[id] = t;
    return id;
}

void Citro2DCanvas::destroyTexture(uint32_t id) {
    auto it = textures_.find(id);
    if (it == textures_.end()) return;
    C3D_TexDelete(&it->second->tex);
    delete it->second;
    textures_.erase(it);
}

void Citro2DCanvas::drawTexture(uint32_t id, float x, float y, float w, float h, float depth) {
    auto it = textures_.find(id);
    float sx = shiftX(x, depth), sy = shiftY(y, depth);
    if (it == textures_.end() || !visible(sx, sy, w, h) || !reserve(1)) return;
    Texture* t = it->second;
    C2D_Image img{&t->tex, &t->sub};
    C2D_DrawImageAt(img, sx, sy, 0.5f, nullptr,
                    w / static_cast<float>(t->sub.width), h / static_cast<float>(t->sub.height));
}

void Citro2DCanvas::setClip(const Rect& r) {
    // The framebuffer is rotated 90 degrees CCW (240x400 / 240x320), so the scissor rect
    // passed to C3D_SetScissor below is rotated too.
    int screenH = (activeTarget_ == ScreenTarget::Bottom) ? BOTTOM_SCREEN_H : TOP_SCREEN_H;
    int screenW = (activeTarget_ == ScreenTarget::Bottom) ? BOTTOM_SCREEN_W : TOP_SCREEN_W;
    u32 left   = static_cast<u32>(std::clamp<int>(static_cast<int>(r.x), 0, screenW));
    u32 right  = static_cast<u32>(std::clamp<int>(static_cast<int>(r.x + r.w), 0, screenW));
    u32 top    = static_cast<u32>(std::clamp<int>(static_cast<int>(r.y), 0, screenH));
    u32 bottom = static_cast<u32>(std::clamp<int>(static_cast<int>(r.y + r.h), 0, screenH));
    // Citro2D batches draws and only submits them on a texture or mode change. Submit
    // what's pending first, or it gets drawn with the new scissor and parts of it (like
    // the header's last few glyphs) get clipped away.
    C2D_Flush();
    clip_ = Rect{static_cast<float>(left), static_cast<float>(top),
                 static_cast<float>(right - left), static_cast<float>(bottom - top)};
    C3D_SetScissor(GPU_SCISSOR_NORMAL,
                   static_cast<u32>(screenH) - bottom,
                   left,
                   static_cast<u32>(screenH) - top,
                   right);
}

void Citro2DCanvas::clearClip() {
    C2D_Flush();
    bool bottomScreen = activeTarget_ == ScreenTarget::Bottom;
    clip_ = Rect{0.0f, 0.0f, static_cast<float>(bottomScreen ? BOTTOM_SCREEN_W : TOP_SCREEN_W),
                 static_cast<float>(bottomScreen ? BOTTOM_SCREEN_H : TOP_SCREEN_H)};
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
