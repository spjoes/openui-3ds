#include "openui3ds/sdl2_canvas.hpp"

#ifndef __3DS__
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace openui3ds {

namespace {

// 5x7 bitmap font for ASCII 32..126, so the simulator needs no font files
static const uint8_t FONT_5X7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, // ' '
    {0x00,0x00,0x5F,0x00,0x00}, // '!'
    {0x00,0x07,0x00,0x07,0x00}, // '"'
    {0x14,0x7F,0x14,0x7F,0x14}, // '#'
    {0x24,0x2A,0x7F,0x2A,0x12}, // '$'
    {0x23,0x13,0x08,0x64,0x62}, // '%'
    {0x36,0x49,0x55,0x22,0x50}, // '&'
    {0x00,0x05,0x03,0x00,0x00}, // '''
    {0x00,0x1C,0x22,0x41,0x00}, // '('
    {0x00,0x41,0x22,0x1C,0x00}, // ')'
    {0x14,0x08,0x3E,0x08,0x14}, // '*'
    {0x08,0x08,0x3E,0x08,0x08}, // '+'
    {0x00,0x50,0x30,0x00,0x00}, // ','
    {0x08,0x08,0x08,0x08,0x08}, // '-'
    {0x00,0x60,0x60,0x00,0x00}, // '.'
    {0x20,0x10,0x08,0x04,0x02}, // '/'
    {0x3E,0x51,0x49,0x45,0x3E}, // '0'
    {0x00,0x42,0x7F,0x40,0x00}, // '1'
    {0x42,0x61,0x51,0x49,0x46}, // '2'
    {0x21,0x41,0x45,0x4B,0x31}, // '3'
    {0x18,0x14,0x12,0x7F,0x10}, // '4'
    {0x27,0x45,0x45,0x45,0x39}, // '5'
    {0x3C,0x4A,0x49,0x49,0x30}, // '6'
    {0x01,0x71,0x09,0x05,0x03}, // '7'
    {0x36,0x49,0x49,0x49,0x36}, // '8'
    {0x06,0x49,0x49,0x29,0x1E}, // '9'
    {0x00,0x36,0x36,0x00,0x00}, // ':'
    {0x00,0x56,0x36,0x00,0x00}, // ';'
    {0x08,0x14,0x22,0x41,0x00}, // '<'
    {0x14,0x14,0x14,0x14,0x14}, // '='
    {0x00,0x41,0x22,0x14,0x08}, // '>'
    {0x02,0x01,0x51,0x09,0x06}, // '?'
    {0x32,0x49,0x79,0x41,0x3E}, // '@'
    {0x7E,0x11,0x11,0x11,0x7E}, // 'A'
    {0x7F,0x49,0x49,0x49,0x36}, // 'B'
    {0x3E,0x41,0x41,0x41,0x22}, // 'C'
    {0x7F,0x41,0x41,0x22,0x1C}, // 'D'
    {0x7F,0x49,0x49,0x49,0x41}, // 'E'
    {0x7F,0x09,0x09,0x09,0x01}, // 'F'
    {0x3E,0x41,0x49,0x49,0x7A}, // 'G'
    {0x7F,0x08,0x08,0x08,0x7F}, // 'H'
    {0x00,0x41,0x7F,0x41,0x00}, // 'I'
    {0x20,0x40,0x41,0x3F,0x01}, // 'J'
    {0x7F,0x08,0x14,0x22,0x41}, // 'K'
    {0x7F,0x40,0x40,0x40,0x40}, // 'L'
    {0x7F,0x02,0x0C,0x02,0x7F}, // 'M'
    {0x7F,0x04,0x08,0x10,0x7F}, // 'N'
    {0x3E,0x41,0x41,0x41,0x3E}, // 'O'
    {0x7F,0x09,0x09,0x09,0x06}, // 'P'
    {0x3E,0x41,0x51,0x21,0x5E}, // 'Q'
    {0x7F,0x09,0x19,0x29,0x46}, // 'R'
    {0x46,0x49,0x49,0x49,0x31}, // 'S'
    {0x01,0x01,0x7F,0x01,0x01}, // 'T'
    {0x3F,0x40,0x40,0x40,0x3F}, // 'U'
    {0x1F,0x20,0x40,0x20,0x1F}, // 'V'
    {0x3F,0x40,0x38,0x40,0x3F}, // 'W'
    {0x63,0x14,0x08,0x14,0x63}, // 'X'
    {0x07,0x08,0x70,0x08,0x07}, // 'Y'
    {0x61,0x51,0x49,0x45,0x43}, // 'Z'
    {0x00,0x7F,0x41,0x41,0x00}, // '['
    {0x02,0x04,0x08,0x10,0x20}, // '\'
    {0x00,0x41,0x41,0x7F,0x00}, // ']'
    {0x04,0x02,0x01,0x02,0x04}, // '^'
    {0x40,0x40,0x40,0x40,0x40}, // '_'
    {0x00,0x01,0x02,0x04,0x00}, // '`'
    {0x20,0x54,0x54,0x54,0x78}, // 'a'
    {0x7F,0x48,0x44,0x44,0x38}, // 'b'
    {0x38,0x44,0x44,0x44,0x20}, // 'c'
    {0x38,0x44,0x44,0x48,0x7F}, // 'd'
    {0x38,0x54,0x54,0x54,0x18}, // 'e'
    {0x08,0x7E,0x09,0x01,0x02}, // 'f'
    {0x0C,0x52,0x52,0x52,0x3E}, // 'g'
    {0x7F,0x08,0x04,0x04,0x78}, // 'h'
    {0x00,0x44,0x7D,0x40,0x00}, // 'i'
    {0x20,0x40,0x44,0x3D,0x00}, // 'j'
    {0x7F,0x10,0x28,0x44,0x00}, // 'k'
    {0x00,0x41,0x7F,0x40,0x00}, // 'l'
    {0x7C,0x04,0x18,0x04,0x78}, // 'm'
    {0x7C,0x08,0x04,0x04,0x78}, // 'n'
    {0x38,0x44,0x44,0x44,0x38}, // 'o'
    {0x7C,0x14,0x14,0x14,0x08}, // 'p'
    {0x08,0x14,0x14,0x18,0x7C}, // 'q'
    {0x7C,0x08,0x04,0x04,0x08}, // 'r'
    {0x48,0x54,0x54,0x54,0x20}, // 's'
    {0x04,0x3F,0x44,0x40,0x20}, // 't'
    {0x3C,0x40,0x40,0x20,0x7C}, // 'u'
    {0x1C,0x20,0x40,0x20,0x1C}, // 'v'
    {0x3C,0x40,0x30,0x40,0x3C}, // 'w'
    {0x44,0x28,0x10,0x28,0x44}, // 'x'
    {0x0C,0x50,0x50,0x50,0x3C}, // 'y'
    {0x44,0x64,0x54,0x4C,0x44}, // 'z'
    {0x00,0x08,0x36,0x41,0x00}, // '{'
    {0x00,0x00,0x7F,0x00,0x00}, // '|'
    {0x00,0x41,0x36,0x08,0x00}, // '}'
    {0x08,0x04,0x08,0x10,0x08}  // '~'
};

constexpr int GAP_PX = 8;

} // namespace

SDL2Canvas::SDL2Canvas(int scale) : scale_(scale) {}

SDL2Canvas::~SDL2Canvas() {
    shutdown();
}

bool SDL2Canvas::init() {
    if (initialized_) return true;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return false;

    int winW = TOP_SCREEN_W * scale_;
    int winH = (TOP_SCREEN_H + GAP_PX + BOTTOM_SCREEN_H) * scale_;
    window_ = SDL_CreateWindow("OpenUI 3DS Native Renderer (Dual-Screen Simulator)",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               winW, winH, SDL_WINDOW_SHOWN);
    if (!window_) return false;

    // Headless runs (CI, render-check) have no display to sync to, and SDL would sleep
    // through every present to fake one.
    const char* driver = SDL_GetCurrentVideoDriver();
    bool headless = driver && std::strcmp(driver, "dummy") == 0;
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | (headless ? 0 : SDL_RENDERER_PRESENTVSYNC));
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) return false;
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    topLeftTex_  = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, TOP_SCREEN_W, TOP_SCREEN_H);
    topRightTex_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, TOP_SCREEN_W, TOP_SCREEN_H);
    bottomTex_   = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, BOTTOM_SCREEN_W, BOTTOM_SCREEN_H);

    initialized_ = (topLeftTex_ && topRightTex_ && bottomTex_);
    return initialized_;
}

void SDL2Canvas::shutdown() {
    if (!initialized_) return;
    for (auto& kv : textures_) SDL_DestroyTexture(kv.second);
    textures_.clear();
    if (topLeftTex_) SDL_DestroyTexture(topLeftTex_);
    if (topRightTex_) SDL_DestroyTexture(topRightTex_);
    if (bottomTex_) SDL_DestroyTexture(bottomTex_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    topLeftTex_ = topRightTex_ = bottomTex_ = nullptr;
    renderer_ = nullptr;
    window_ = nullptr;
    SDL_Quit();
    initialized_ = false;
}

void SDL2Canvas::pollInput(InputState& out) {
    out = InputState{};
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            out.quitRequested = true;
        } else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
            switch (ev.key.keysym.sym) {
                case SDLK_ESCAPE: out.quitRequested = true; break;
                case SDLK_RETURN:
                case SDLK_z:      out.keysDown |= InputState::BTN_A; break;
                case SDLK_BACKSPACE:
                case SDLK_x:      out.keysDown |= InputState::BTN_B; break;
                case SDLK_a:      out.keysDown |= InputState::BTN_X; break;
                case SDLK_s:      out.keysDown |= InputState::BTN_Y; break;
                case SDLK_UP:     out.keysDown |= InputState::BTN_UP; break;
                case SDLK_DOWN:   out.keysDown |= InputState::BTN_DOWN; break;
                case SDLK_LEFT:   out.keysDown |= InputState::BTN_LEFT; break;
                case SDLK_RIGHT:  out.keysDown |= InputState::BTN_RIGHT; break;
                case SDLK_q:      out.keysDown |= InputState::BTN_L; break;
                case SDLK_w:      out.keysDown |= InputState::BTN_R; break;
                case SDLK_TAB:    out.keysDown |= InputState::BTN_SELECT; break;
                case SDLK_LEFTBRACKET:  simSlider3D_ = std::max(0.0f, simSlider3D_ - 0.2f); break;
                case SDLK_RIGHTBRACKET: simSlider3D_ = std::min(1.0f, simSlider3D_ + 0.2f); break;
                default: break;
            }
        }
    }

    const uint8_t* ks = SDL_GetKeyboardState(nullptr);
    if (ks[SDL_SCANCODE_UP])    { out.keysHeld |= InputState::BTN_UP;    out.circleY =  1.0f; }
    if (ks[SDL_SCANCODE_DOWN])  { out.keysHeld |= InputState::BTN_DOWN;  out.circleY = -1.0f; }
    if (ks[SDL_SCANCODE_LEFT])  out.keysHeld |= InputState::BTN_LEFT;
    if (ks[SDL_SCANCODE_RIGHT]) out.keysHeld |= InputState::BTN_RIGHT;

    int mx = 0, my = 0;
    uint32_t mb = SDL_GetMouseState(&mx, &my);
    bool down = (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;

    // Map mouse coordinates into the centered 320x240 bottom screen
    int botOffsetX = ((TOP_SCREEN_W - BOTTOM_SCREEN_W) / 2) * scale_;
    int botOffsetY = (TOP_SCREEN_H + GAP_PX) * scale_;
    float bx = static_cast<float>(mx - botOffsetX) / static_cast<float>(scale_);
    float by = static_cast<float>(my - botOffsetY) / static_cast<float>(scale_);
    bool inBottom = (bx >= 0 && bx < BOTTOM_SCREEN_W && by >= 0 && by < BOTTOM_SCREEN_H);

    bool held = down && inBottom;
    out.touchHeld = held;
    out.touchDown = held && !prevMouseDown_;
    out.touchUp   = prevMouseDown_ && !held;
    if (held) {
        lastTouchX_ = bx;
        lastTouchY_ = by;
    }
    out.touchX = lastTouchX_;
    out.touchY = lastTouchY_;
    prevMouseDown_ = held;
    out.slider3D = simSlider3D_;
}

void SDL2Canvas::beginFrame() {}

void SDL2Canvas::beginScreen(ScreenTarget target, Color clearColor) {
    SDL_Texture* tex = (target == ScreenTarget::TopLeft)  ? topLeftTex_
                     : (target == ScreenTarget::TopRight) ? topRightTex_
                                                          : bottomTex_;
    SDL_SetRenderTarget(renderer_, tex);
    SDL_RenderSetClipRect(renderer_, nullptr);
    SDL_SetRenderDrawColor(renderer_, clearColor.r, clearColor.g, clearColor.b, clearColor.a);
    SDL_RenderClear(renderer_);
}

void SDL2Canvas::endFrame() {
    SDL_SetRenderTarget(renderer_, nullptr);
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);

    SDL_Rect topDst{0, 0, TOP_SCREEN_W * scale_, TOP_SCREEN_H * scale_};
    SDL_RenderCopy(renderer_, topLeftTex_, nullptr, &topDst);

    // With the 3D slider up, add the right-eye image in cyan to show the parallax
    if (simSlider3D_ > 0.01f) {
        SDL_SetTextureBlendMode(topRightTex_, SDL_BLENDMODE_ADD);
        SDL_SetTextureColorMod(topRightTex_, 0, 120, 160);
        SDL_SetTextureAlphaMod(topRightTex_, static_cast<uint8_t>(simSlider3D_ * 110.0f));
        SDL_RenderCopy(renderer_, topRightTex_, nullptr, &topDst);
        SDL_SetTextureBlendMode(topRightTex_, SDL_BLENDMODE_NONE);
        SDL_SetTextureColorMod(topRightTex_, 255, 255, 255);
        SDL_SetTextureAlphaMod(topRightTex_, 255);
    }

    int botX = ((TOP_SCREEN_W - BOTTOM_SCREEN_W) / 2) * scale_;
    int botY = (TOP_SCREEN_H + GAP_PX) * scale_;
    SDL_Rect botDst{botX, botY, BOTTOM_SCREEN_W * scale_, BOTTOM_SCREEN_H * scale_};
    SDL_RenderCopy(renderer_, bottomTex_, nullptr, &botDst);

    SDL_SetRenderDrawColor(renderer_, 50, 62, 85, 255);
    SDL_RenderDrawRect(renderer_, &topDst);
    SDL_RenderDrawRect(renderer_, &botDst);

    if (!pendingShot_.empty()) {
        saveScreenshotBMP(pendingShot_);
        pendingShot_.clear();
    }
    SDL_RenderPresent(renderer_);
}

void SDL2Canvas::drawRect(float x, float y, float w, float h, Color color, float depth) {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_FRect r{shiftX(x, depth), shiftY(y, depth), w, h};
    SDL_RenderFillRectF(renderer_, &r);
}

void SDL2Canvas::drawRectOutline(float x, float y, float w, float h, float thickness, Color color, float depth) {
    float sx = shiftX(x, depth);
    float sy = shiftY(y, depth);
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    SDL_FRect top{sx, sy, w, thickness};
    SDL_FRect bot{sx, sy + h - thickness, w, thickness};
    SDL_FRect lft{sx, sy, thickness, h};
    SDL_FRect rgt{sx + w - thickness, sy, thickness, h};
    SDL_RenderFillRectF(renderer_, &top);
    SDL_RenderFillRectF(renderer_, &bot);
    SDL_RenderFillRectF(renderer_, &lft);
    SDL_RenderFillRectF(renderer_, &rgt);
}

void SDL2Canvas::drawLine(float x1, float y1, float x2, float y2, float thickness, Color color, float depth) {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    float sx1 = shiftX(x1, depth), sy1 = shiftY(y1, depth);
    float sx2 = shiftX(x2, depth), sy2 = shiftY(y2, depth);
    SDL_RenderDrawLineF(renderer_, sx1, sy1, sx2, sy2);
    if (thickness > 1.2f) {
        SDL_RenderDrawLineF(renderer_, sx1, sy1 + 1.0f, sx2, sy2 + 1.0f);
        SDL_RenderDrawLineF(renderer_, sx1 + 1.0f, sy1, sx2 + 1.0f, sy2);
    }
}

void SDL2Canvas::drawCircle(float cx, float cy, float radius, Color color, float depth) {
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    float scx = shiftX(cx, depth);
    float scy = shiftY(cy, depth);
    int r = static_cast<int>(std::ceil(radius));
    for (int dy = -r; dy <= r; ++dy) {
        float dx = std::sqrt(std::max(0.0f, radius * radius - static_cast<float>(dy * dy)));
        SDL_RenderDrawLineF(renderer_, scx - dx, scy + dy, scx + dx, scy + dy);
    }
}

void SDL2Canvas::drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color color, float depth) {
    SDL_Vertex verts[3];
    SDL_Color sc{color.r, color.g, color.b, color.a};
    verts[0] = {{shiftX(x0, depth), shiftY(y0, depth)}, sc, {0, 0}};
    verts[1] = {{shiftX(x1, depth), shiftY(y1, depth)}, sc, {0, 0}};
    verts[2] = {{shiftX(x2, depth), shiftY(y2, depth)}, sc, {0, 0}};
    SDL_RenderGeometry(renderer_, nullptr, verts, 3, nullptr, 0);
}

// Maps UTF-8 onto the ASCII the 5x7 font has. On 3DS, Citro2D draws UTF-8 with the system font.
static std::string utf8ToBitmapText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 < 0x80) {
            out.push_back(static_cast<char>(b0));
            i += 1;
            continue;
        }
        uint32_t cp = 0;
        if ((b0 & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
            i += 2;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((b0 & 0x0F) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F);
            i += 3;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = ((b0 & 0x07) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
                 ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(s[i + 3]) & 0x3F);
            i += 4;
        } else {
            i += 1;
            continue;
        }

        switch (cp) {
            case 0x2013: case 0x2014: case 0x2212: out += "-"; break;   // en/em dash, minus
            case 0x2018: case 0x2019: out += "'"; break;                // curly single quotes
            case 0x201C: case 0x201D: out += "\""; break;               // curly double quotes
            case 0x2026: out += "..."; break;                           // ellipsis
            case 0x00B7: case 0x2022: out += "|"; break;                // middle dot, bullet
            case 0x2192: out += "->"; break;                            // right arrow
            case 0x2190: out += "<-"; break;                            // left arrow
            case 0x00D7: out += "x"; break;                             // multiplication sign
            case 0x00A0: out += " "; break;                             // nbsp
            default:
                if (cp >= 0xC0 && cp <= 0xC5) out.push_back('A');
                else if (cp == 0xC7) out.push_back('C');
                else if (cp >= 0xC8 && cp <= 0xCB) out.push_back('E');
                else if (cp >= 0xCC && cp <= 0xCF) out.push_back('I');
                else if (cp == 0xD1) out.push_back('N');
                else if (cp >= 0xD2 && cp <= 0xD6) out.push_back('O');
                else if (cp >= 0xD9 && cp <= 0xDC) out.push_back('U');
                else if (cp == 0xDD) out.push_back('Y');
                else if (cp >= 0xE0 && cp <= 0xE5) out.push_back('a');
                else if (cp == 0xE7) out.push_back('c');
                else if (cp >= 0xE8 && cp <= 0xEB) out.push_back('e');
                else if (cp >= 0xEC && cp <= 0xEF) out.push_back('i');
                else if (cp == 0xF1) out.push_back('n');
                else if (cp >= 0xF2 && cp <= 0xF6) out.push_back('o');
                else if (cp >= 0xF9 && cp <= 0xFC) out.push_back('u');
                else if (cp == 0xFD || cp == 0xFF) out.push_back('y');
                break;
        }
    }
    return out;
}

float SDL2Canvas::measureTextWidth(const std::string& text, float scale) {
    return widthCache_.get(text, scale, [](const std::string& s, float sc) {
        std::string clean = utf8ToBitmapText(s);
        float px = std::max(1.0f, sc * 2.2f);
        return static_cast<float>(clean.size()) * (6.0f * px);
    });
}

float SDL2Canvas::measureTextHeight(float scale) {
    float px = std::max(1.0f, scale * 2.2f);
    return 8.0f * px;
}

void SDL2Canvas::drawGlyph5x7(float x, float y, float px, Color color, char c) {
    if (c < 32 || c > 126) c = '?';
    const uint8_t* cols = FONT_5X7[c - 32];
    SDL_SetRenderDrawColor(renderer_, color.r, color.g, color.b, color.a);
    for (int col = 0; col < 5; ++col) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; ++row) {
            if (bits & (1u << row)) {
                SDL_FRect r{x + col * px, y + row * px, px, px};
                SDL_RenderFillRectF(renderer_, &r);
            }
        }
    }
}

void SDL2Canvas::drawText(float x, float y, float scale, Color color, const std::string& text, float depth) {
    std::string clean = utf8ToBitmapText(text);
    float px = std::max(1.0f, scale * 2.2f);
    float sx = shiftX(x, depth);
    float sy = shiftY(y, depth);
    float advance = 6.0f * px;
    for (size_t i = 0; i < clean.size(); ++i) {
        drawGlyph5x7(sx + static_cast<float>(i) * advance, sy, px, color, clean[i]);
    }
}

uint32_t SDL2Canvas::createTexture(const uint8_t* rgba, int w, int h) {
    if (!renderer_ || !rgba || w <= 0 || h <= 0) return 0;
    SDL_Texture* tex = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) return 0;
    SDL_UpdateTexture(tex, nullptr, rgba, w * 4);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
    uint32_t id = nextTextureId_++;
    textures_[id] = tex;
    return id;
}

void SDL2Canvas::destroyTexture(uint32_t id) {
    auto it = textures_.find(id);
    if (it == textures_.end()) return;
    SDL_DestroyTexture(it->second);
    textures_.erase(it);
}

void SDL2Canvas::drawTexture(uint32_t id, float x, float y, float w, float h, float depth) {
    auto it = textures_.find(id);
    if (it == textures_.end()) return;
    SDL_FRect dst{shiftX(x, depth), shiftY(y, depth), w, h};
    SDL_RenderCopyF(renderer_, it->second, nullptr, &dst);
}

void SDL2Canvas::setClip(const Rect& r) {
    SDL_Rect sr{static_cast<int>(r.x), static_cast<int>(r.y),
                static_cast<int>(r.w), static_cast<int>(r.h)};
    SDL_RenderSetClipRect(renderer_, &sr);
}

void SDL2Canvas::clearClip() {
    SDL_RenderSetClipRect(renderer_, nullptr);
}

bool SDL2Canvas::openKeyboard(const std::string& hint, const std::string& initial, std::string& outText) {
    std::cout << "\n[3DS swkbd simulator] " << hint << " (current: \"" << initial << "\") > " << std::flush;
    std::string line;
    if (!std::getline(std::cin, line)) return false;
    outText = line;
    return true;
}

uint64_t SDL2Canvas::nowMs() const {
    return SDL_GetTicks64();
}

bool SDL2Canvas::saveScreenshotBMP(const std::string& path) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return false;
    SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_RGBA32, surf->pixels, surf->pitch);
    bool ok = (SDL_SaveBMP(surf, path.c_str()) == 0);
    SDL_FreeSurface(surf);
    return ok;
}

} // namespace openui3ds
#endif
