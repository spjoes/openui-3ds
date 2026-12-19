// Streaming must not change what ends up on screen (OpenUI Lang 1.0, section 4).
//
// For every built-in demo, every examples/*.oui and every tests/render/*.oui, this streams
// the program through the real renderer one byte at a time and, separately, in random
// chunks, drawing a full frame (both screens, 3D on) after every chunk. When the stream
// ends, the final frame must match a frame from the same program parsed in one go, draw
// call for draw call, on the top screen and in both bottom-screen modes.
//
// Frames are compared as a list of draw calls from a recording canvas with a frozen clock
// and fixed text metrics, so the comparison is exact and doesn't depend on a GPU or fonts.
//
// Two more checks use the same renderer and canvas:
// - Controls used mid-stream: each Input, Switch, Select, Slider and radio button is used
//   in the first frame it can be tapped, while the rest of the program streams in. Its value
//   must survive the rest of the stream, and typed text must still be on screen.
// - With a fixtures folder as the argument, the 12 official interaction cases run through
//   the renderer: each click and each typed text is a tap on the widget drawn on the
//   touchscreen, at its center, scrolling the screen first if it is out of view.

#include "app/demos.hpp"
#include "openui/runtime.hpp"
#include "openui/schema.hpp"
#include "openui3ds/canvas.hpp"
#include "openui3ds/image_cache.hpp"
#include "openui3ds/renderer.hpp"
#include "src/openui3ds/renderer_internal.hpp"
#include "tests/interactions.hpp"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace openui;
using namespace openui3ds;

namespace {

constexpr uint64_t kClockMs = 100000;  // frozen, so spinners and blinking carets hold still

class RecordingCanvas : public Canvas {
public:
    std::string log;
    size_t calls = 0;

    bool init() override { return true; }
    void shutdown() override {}
    void pollInput(InputState&) override {}

    void beginFrame() override { log.clear(); calls = 0; }
    void beginScreen(ScreenTarget target, Color c) override {
        rec("screen %d %s", static_cast<int>(target), col(c).c_str());
    }
    void endFrame() override {}

    void drawRect(float x, float y, float w, float h, Color c, float d) override {
        rec("rect %.2f %.2f %.2f %.2f %s %.2f", sx(x, d), y, w, h, col(c).c_str(), d);
    }
    void drawRectOutline(float x, float y, float w, float h, float t, Color c, float d) override {
        rec("outline %.2f %.2f %.2f %.2f %.2f %s %.2f", sx(x, d), y, w, h, t, col(c).c_str(), d);
    }
    void drawLine(float x1, float y1, float x2, float y2, float t, Color c, float d) override {
        rec("line %.2f %.2f %.2f %.2f %.2f %s %.2f", sx(x1, d), y1, sx(x2, d), y2, t, col(c).c_str(), d);
    }
    void drawCircle(float cx, float cy, float r, Color c, float d) override {
        rec("circle %.2f %.2f %.2f %s %.2f", sx(cx, d), cy, r, col(c).c_str(), d);
    }
    void drawTriangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c, float d) override {
        rec("tri %.2f %.2f %.2f %.2f %.2f %.2f %s %.2f", sx(x0, d), y0, sx(x1, d), y1, sx(x2, d), y2, col(c).c_str(), d);
    }
    // Fixed metrics: every code point is 20 units wide at scale 1.
    float measureTextWidth(const std::string& text, float scale) override {
        size_t points = 0;
        for (unsigned char ch : text) points += (ch & 0xC0) != 0x80;
        return static_cast<float>(points) * 20.0f * scale;
    }
    float measureTextHeight(float scale) override { return 30.0f * scale; }
    void drawText(float x, float y, float scale, Color c, const std::string& text, float d) override {
        rec("text %.2f %.2f %.3f %s %.2f ", sx(x, d), y, scale, col(c).c_str(), d);
        log += text;
        log += '\n';
    }
    // Texture ids depend on when each image finished decoding, so frames record a texture by
    // its size instead. texturesCreated tells capture() when every image has decoded.
    size_t texturesCreated = 0;
    uint32_t createTexture(const uint8_t*, int w, int h) override {
        textureSizes_.push_back(std::to_string(w) + "x" + std::to_string(h));
        ++texturesCreated;
        return static_cast<uint32_t>(textureSizes_.size());
    }
    void drawTexture(uint32_t tex, float x, float y, float w, float h, float d) override {
        rec("texture %s %.2f %.2f %.2f %.2f %.2f", textureSizes_.at(tex - 1).c_str(), sx(x, d), y, w, h, d);
    }
    void setClip(const Rect& r) override { rec("clip %.2f %.2f %.2f %.2f", r.x, r.y, r.w, r.h); }
    void clearClip() override { rec("noclip"); }
    // The software keyboard. A test sets keyboardText before tapping an Input.
    std::string keyboardText;
    int keyboardOpened = 0;
    bool openKeyboard(const std::string&, const std::string&, std::string& out) override {
        ++keyboardOpened;
        out = keyboardText;
        return true;
    }
    uint64_t nowMs() const override { return kClockMs; }

private:
    std::vector<std::string> textureSizes_;

    float sx(float x, float depth) const { return x + parallaxScale_ * depth; }
    static std::string col(Color c) {
        char b[16];
        std::snprintf(b, sizeof(b), "%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
        return b;
    }
    __attribute__((format(printf, 2, 3))) void rec(const char* fmt, ...) {
        char b[256];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(b, sizeof(b), fmt, ap);
        va_end(ap);
        log += b;
        log += '\n';
        ++calls;
    }
};

// The tools the demos call, with fixed answers so both runs see the same data.
void registerTools(Session& s) {
    s.registerTool("3ds_hardware", [](const Value&) -> ToolCallResult {
        return {true, Value::makeObject({
            {"platform", Value::makeString("3DS")}, {"batteryPercent", Value::makeNumber(80)},
            {"charging", Value::makeBool(false)}, {"wifiLevel", Value::makeNumber(3)},
            {"slider3D", Value::makeNumber(1)}, {"accelX", Value::makeNumber(0)},
            {"accelY", Value::makeNumber(0)}, {"uptimeSeconds", Value::makeNumber(42)}}), ""};
    });
    s.registerTool("listTickets", [](const Value&) -> ToolCallResult {
        Array rows;
        rows.push_back(Value::makeObject({{"title", Value::makeString("Ticket")},
                                          {"priority", Value::makeString("high")},
                                          {"score", Value::makeNumber(91)}}));
        return {true, Value::makeObject({{"rows", Value::makeArray(std::move(rows))}}), ""};
    });
    s.registerTool("resolveTop", [](const Value&) -> ToolCallResult {
        return {true, Value::makeObject({{"resolved", Value::makeNumber(1)}}), ""};
    });
}

struct Shots {
    std::string top;      // the whole frame with the default bottom-screen mode
    std::string inspect;  // the whole frame with the stream / $state inspector on the bottom
};

// Images decode one per frame, so draw until a frame decodes nothing new, then capture the
// frame in both bottom-screen modes.
Shots capture(Renderer& r, Session& s, RecordingCanvas& c) {
    for (int quiet = 0, guard = 0; quiet < 3 && guard < 200; ++guard) {
        size_t before = c.texturesCreated;
        r.renderFrame(c, s, 1.0f);
        quiet = c.texturesCreated == before ? quiet + 1 : 0;
    }
    Shots out;
    out.top = c.log;
    r.cycleBottomMode();
    r.renderFrame(c, s, 1.0f);
    out.inspect = c.log;
    r.cycleBottomMode();
    return out;
}

Shots oneShot(const LibrarySpec& lib, const std::string& src) {
    Session s(lib);
    registerTools(s);
    Renderer r;
    RecordingCanvas c;
    s.setProgram(src);
    s.tick(kClockMs);
    return capture(r, s, c);
}

struct Streamed {
    Shots shots;
    size_t frames = 0;
    size_t firstUiAt = 0;  // bytes received when a component first appeared on screen
};

Streamed streamed(const LibrarySpec& lib, const std::string& src, const std::vector<size_t>& cuts) {
    Session s(lib);
    registerTools(s);
    Renderer r;
    RecordingCanvas c;
    s.reset();
    Streamed out;
    size_t pos = 0;
    for (size_t cut : cuts) {
        s.pushChunk(src.substr(pos, cut - pos));
        pos = cut;
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        ++out.frames;
        if (!out.firstUiAt && r.metrics().nodeCount > 0) out.firstUiAt = pos;
    }
    s.finishStream();
    s.tick(kClockMs);
    out.shots = capture(r, s, c);
    return out;
}

// Line number and text of the first difference, for the failure message.
std::string firstDifference(const std::string& a, const std::string& b) {
    std::istringstream sa(a), sb(b);
    std::string la, lb;
    for (int line = 1;; ++line) {
        bool ga = static_cast<bool>(std::getline(sa, la));
        bool gb = static_cast<bool>(std::getline(sb, lb));
        if (!ga && !gb) return "";
        if (!ga) la = "<end>";
        if (!gb) lb = "<end>";
        if (la != lb) {
            return "draw call " + std::to_string(line) + "\n        one-shot: " + la + "\n        streamed: " + lb;
        }
    }
}

// A finger on the touchscreen: press and release at one point, without moving.
void tapAt(Renderer& r, Session& s, Canvas& c, float x, float y) {
    InputState in;
    in.touchDown = in.touchHeld = true;
    in.touchX = x;
    in.touchY = y;
    r.handleInput(in, s, c);
    InputState up;
    up.touchUp = true;
    up.touchX = x;
    up.touchY = y;
    r.handleInput(up, s, c);
}

// Draws a frame, finds the widget, scrolls it into view with a drag if needed, and taps it.
// match picks the widget out of the frame's tap targets.
template <typename Match>
bool tapWidget(Renderer& r, Session& s, RecordingCanvas& c, Match&& match, std::string& reason) {
    constexpr float viewTop = detail::HEADER_H + 2.0f;
    constexpr float viewBottom = BOTTOM_SCREEN_H - detail::DOCK_H - 2.0f;
    for (int attempt = 0; attempt < 30; ++attempt) {
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        const auto& ws = r.widgets();
        auto it = std::find_if(ws.begin(), ws.end(), match);
        if (it == ws.end()) {
            reason += "no such widget on the touchscreen\n";
            return false;
        }
        float cx = it->bounds.x + it->bounds.w * 0.5f;
        float cy = it->bounds.y + std::min(it->bounds.h * 0.5f, 8.0f);
        if (cy >= viewTop && cy <= viewBottom) {
            tapAt(r, s, c, cx, cy);
            s.tick(kClockMs);
            r.renderFrame(c, s, 1.0f);
            return true;
        }
        // Drag toward the middle of the view by at most 80 units: down to scroll up, up to scroll down.
        float dy = std::clamp((viewTop + viewBottom) * 0.5f - cy, -80.0f, 80.0f);
        float y0 = (viewTop + viewBottom) * 0.5f - dy * 0.5f;
        InputState down;
        down.touchDown = down.touchHeld = true;
        down.touchX = 160.0f;
        down.touchY = y0;
        r.handleInput(down, s, c);
        InputState drag;
        drag.touchHeld = true;
        drag.touchX = 160.0f;
        drag.touchY = y0 + dy;
        r.handleInput(drag, s, c);
        InputState up;
        up.touchUp = true;
        up.touchX = 160.0f;
        up.touchY = y0 + dy;
        r.handleInput(up, s, c);
    }
    reason += "could not scroll the widget into view\n";
    return false;
}

// Level 2 through the renderer: clicks and typing are taps on the drawn widgets.
class RendererDriver : public interactions::Driver {
public:
    void mounted(Session& s) override {
        s.tick(kClockMs);
        r_.renderFrame(c_, s, 1.0f);
    }
    bool click(Session& s, const std::string& id, std::string& reason) override {
        auto isButton = [&](const InteractiveWidget& w) {
            return w.kind == InteractiveWidget::Kind::Button && w.statementId == id;
        };
        if (!tapWidget(r_, s, c_, isButton, reason)) {
            reason = "Button " + id + ": " + reason;
            return false;
        }
        return true;
    }
    bool type(Session& s, const std::string& id, const std::string& text, std::string& reason) override {
        auto isInput = [&](const InteractiveWidget& w) {
            return w.kind == InteractiveWidget::Kind::Input && w.statementId == id;
        };
        c_.keyboardText = text;
        int opened = c_.keyboardOpened;
        if (!tapWidget(r_, s, c_, isInput, reason)) {
            reason = "Input " + id + ": " + reason;
            return false;
        }
        if (c_.keyboardOpened != opened + 1) {
            reason += "Input " + id + ": tapping it didn't open the keyboard\n";
            return false;
        }
        return true;
    }

private:
    Renderer r_;
    RecordingCanvas c_;
};

// Uses every form control in the first frame it can be tapped, while the rest of the program
// is still streaming in: types into each Input, and taps each Switch, Select, Slider and
// radio button once. Each control's value must be unchanged when the stream ends, and each
// typed text must still be drawn. A control can be tapped once its statement is complete.
struct MidStreamResult {
    std::string problem;  // "" if every value survived
    size_t used = 0;
    size_t beforeLastChunk = 0;  // used while more of the program had still to arrive
    size_t picked = 0;  // tabs, sections and carousel slides picked mid-stream
};

MidStreamResult useControlsWhileStreaming(const LibrarySpec& lib, const std::string& src, const std::vector<size_t>& cuts) {
    using K = InteractiveWidget::Kind;
    Session s(lib);
    registerTools(s);
    Renderer r;
    RecordingCanvas c;
    s.reset();
    struct Used {
        InteractiveWidget widget;
        std::string text;  // typed into an Input, else empty
        std::string value;  // the control's value after the tap, as JSON
        size_t atByte;
    };
    std::vector<Used> used;
    auto key = [](const InteractiveWidget& w) {
        return std::to_string(static_cast<int>(w.kind)) + "\x1f" + w.formName + "\x1f" + w.fieldName + "\x1f" + w.bindingState;
    };
    auto isControl = [](const InteractiveWidget& w) {
        bool kind = w.kind == K::Input || w.kind == K::Switch || w.kind == K::Select || w.kind == K::Slider || w.kind == K::Radio;
        return kind && (!w.fieldName.empty() || !w.bindingState.empty());
    };
    // The renderer's own state: a Tabs strip without a binding, Accordion and SectionBlock
    // headers, and Carousel arrows. The last target of each in the frame it first appears is
    // tapped, and the pick must still hold when the stream ends.
    auto isLocalPick = [](const InteractiveWidget& w) {
        return (w.kind == K::Tab && w.bindingState.empty()) || w.kind == K::CarouselNav;
    };
    struct Picked {
        std::string id, value;
        size_t atByte;
    };
    std::vector<Picked> picked;
    std::vector<std::string> seen;
    MidStreamResult out;
    size_t pos = 0;
    for (size_t cut : cuts) {
        s.pushChunk(src.substr(pos, cut - pos));
        pos = cut;
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        std::vector<InteractiveWidget> fresh;
        for (const auto& w : r.widgets())
            if (isControl(w) && std::find(seen.begin(), seen.end(), key(w)) == seen.end()) {
                seen.push_back(key(w));
                fresh.push_back(w);
            }
        for (const auto& w : fresh) {
            std::string text = w.kind == K::Input ? "typed" + std::to_string(used.size()) + "@" + std::to_string(pos) : "";
            c.keyboardText = text;
            std::string why;
            auto same = [&](const InteractiveWidget& x) { return key(x) == key(w); };
            if (!tapWidget(r, s, c, same, why)) {
                out.problem = "tapping a control at byte " + std::to_string(pos) + ": " + why;
                return out;
            }
            used.push_back({w, text, detail::readField(s, w).toJson(), pos});
        }
        std::vector<InteractiveWidget> pick;
        for (const auto& w : r.widgets()) {
            if (!isLocalPick(w) || w.id.empty()) continue;
            bool known = std::any_of(picked.begin(), picked.end(), [&](const Picked& p) { return p.id == w.id; });
            if (known) continue;
            auto last = std::find_if(pick.begin(), pick.end(), [&](const InteractiveWidget& x) { return x.id == w.id; });
            if (last == pick.end()) pick.push_back(w);
            else *last = w;
        }
        for (const auto& w : pick) {
            std::string why;
            auto same = [&](const InteractiveWidget& x) {
                return x.kind == w.kind && x.id == w.id && x.extraData.toJson() == w.extraData.toJson();
            };
            if (!tapWidget(r, s, c, same, why)) {
                out.problem = "picking a tab, section or slide at byte " + std::to_string(pos) + ": " + why;
                return out;
            }
            auto it = r.localSelections().find(w.id);
            if (it == r.localSelections().end()) {
                out.problem = "tapping " + w.label + " at byte " + std::to_string(pos) + " picked nothing";
                return out;
            }
            picked.push_back({w.id, it->second, pos});
        }
    }
    s.finishStream();
    s.tick(kClockMs);
    r.renderFrame(c, s, 1.0f);
    out.used = used.size();
    for (const auto& u : used) out.beforeLastChunk += u.atByte < src.size();
    for (const auto& u : used) {
        std::string now = detail::readField(s, u.widget).toJson();
        if (now != u.value) {
            out.problem = "a control used at byte " + std::to_string(u.atByte) + " (" +
                          (u.widget.fieldName.empty() ? u.widget.bindingState : u.widget.fieldName) +
                          ") was reset by later chunks: " + u.value + " became " + now;
            return out;
        }
    }
    out.picked = picked.size();
    for (const auto& p : picked) {
        auto it = r.localSelections().find(p.id);
        std::string now = it == r.localSelections().end() ? "<none>" : it->second;
        if (now != p.value) {
            out.problem = "a tab, section or slide picked at byte " + std::to_string(p.atByte) +
                          " was reset by later chunks: " + p.value + " became " + now;
            return out;
        }
    }
    for (const auto& w : r.widgets()) {
        if (w.kind != K::Input || w.bounds.y + w.bounds.h <= detail::HEADER_H || w.bounds.y >= BOTTOM_SCREEN_H) continue;
        for (const auto& u : used)
            if (key(u.widget) == key(w) && c.log.find(u.text) == std::string::npos)
                out.problem = "text typed at byte " + std::to_string(u.atByte) + " is not drawn in its Input";
    }
    return out;
}

// Chat-library behavior: a FollowUpItem tap sends its text as the next user message, and a
// SectionBlock opens the newest section while it streams, then the first once the stream ends.
std::string checkChatBlocks(const LibrarySpec& lib) {
    {
        Session s(lib);
        Renderer r;
        RecordingCanvas c;
        s.setProgram("root = FollowUpBlock([FollowUpItem(\"Tell me more\"), \"Show an example\"])");
        for (const char* text : {"Tell me more", "Show an example"}) {
            std::string why;
            auto isItem = [&](const InteractiveWidget& w) {
                return w.kind == InteractiveWidget::Kind::ListItem && w.label == text;
            };
            if (!tapWidget(r, s, c, isItem, why)) return std::string("FollowUpItem ") + text + ": " + why;
            const auto& evs = s.emittedEvents();
            if (evs.empty() || evs.back().type != "continue_conversation" || evs.back().humanFriendlyMessage != text)
                return std::string("tapping FollowUpItem ") + text + " didn't send it as a message";
        }
    }
    {
        const std::string src =
            "root = SectionBlock([a, b])\n"
            "a = SectionItem(\"a\", \"First\", [TextContent(\"Alphabody\")])\n"
            "b = SectionItem(\"b\", \"Second\", [TextContent(\"Betabody\")])\n";
        Session s(lib);
        Renderer r;
        RecordingCanvas c;
        s.reset();
        s.pushChunk(src);
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        if (c.log.find("Betabody") == std::string::npos || c.log.find("Alphabody") != std::string::npos)
            return "SectionBlock doesn't show the newest section while it streams";
        s.finishStream();
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        if (c.log.find("Alphabody") == std::string::npos || c.log.find("Betabody") != std::string::npos)
            return "SectionBlock doesn't go back to the first section when the stream ends";
        s.setProgram("root = SectionBlock([SectionItem(\"a\", \"First\", [TextContent(\"Alphabody\")]), "
                     "SectionItem(\"b\", \"Second\", [TextContent(\"Betabody\")])], false)");
        s.tick(kClockMs);
        r.renderFrame(c, s, 1.0f);
        if (c.log.find("Alphabody") == std::string::npos || c.log.find("Betabody") == std::string::npos)
            return "SectionBlock with isFoldable=false doesn't show every section";
    }
    return "";
}

bool readFile(const std::filesystem::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    ImageCache::setNetworkEnabled(false);
    const LibrarySpec lib = createStandard3DSLibrary();

    std::vector<std::pair<std::string, std::string>> programs;
    for (const auto& d : getShowcaseDemos()) programs.emplace_back("demo: " + d.name, d.source);
    for (const char* dir : {"examples", "tests/render"}) {
        std::vector<std::filesystem::path> files;
        for (const auto& e : std::filesystem::directory_iterator(dir)) {
            if (e.path().extension() == ".oui") files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            std::string src;
            if (readFile(f, src)) programs.emplace_back(f.string(), src);
        }
    }

    std::mt19937 rng(20251220);
    int failed = 0;
    size_t totalFrames = 0;
    for (const auto& [name, src] : programs) {
        const Shots expected = oneShot(lib, src);

        std::vector<size_t> byteCuts;
        for (size_t i = 1; i <= src.size(); ++i) byteCuts.push_back(i);
        std::vector<size_t> randomCuts;
        for (size_t i = 0; i < src.size();) {
            i = std::min(src.size(), i + 1 + rng() % 48);
            randomCuts.push_back(i);
        }

        std::string problem;
        Streamed last;
        for (const auto* cuts : {&byteCuts, &randomCuts}) {
            last = streamed(lib, src, *cuts);
            totalFrames += last.frames;
            const char* how = cuts == &byteCuts ? "1 byte at a time" : "in random chunks";
            if (last.shots.top != expected.top) {
                problem = std::string("streamed ") + how + ": " + firstDifference(expected.top, last.shots.top);
            } else if (last.shots.inspect != expected.inspect) {
                problem = std::string("streamed ") + how + ", inspector: " + firstDifference(expected.inspect, last.shots.inspect);
            }
            if (!problem.empty()) {
                // OPENUI_STREAM_DUMP=<dir> writes both frames for a diff tool.
                if (const char* dir = std::getenv("OPENUI_STREAM_DUMP")) {
                    std::string base = std::string(dir) + "/" + std::to_string(failed);
                    std::ofstream(base + "-oneshot.txt") << expected.top << "\n--- inspector ---\n" << expected.inspect;
                    std::ofstream(base + "-streamed.txt") << last.shots.top << "\n--- inspector ---\n" << last.shots.inspect;
                }
                break;
            }
        }

        if (problem.empty()) {
            std::printf("stream-render %-40s ok  %5zu bytes, first component at byte %zu\n",
                        name.c_str(), src.size(), last.firstUiAt);
        } else {
            std::printf("stream-render %-40s FAIL\n    %s\n", name.c_str(), problem.c_str());
            ++failed;
        }
    }
    std::printf("stream-render: %zu programs, %zu streamed frames drawn, %d failed\n",
                programs.size(), totalFrames, failed);

    // Form controls used while streaming, 1 byte at a time.
    size_t usedCount = 0;
    size_t usedEarly = 0;
    size_t pickedCount = 0;
    int usingFailed = 0;
    for (const auto& [name, src] : programs) {
        std::vector<size_t> byteCuts;
        for (size_t i = 1; i <= src.size(); ++i) byteCuts.push_back(i);
        MidStreamResult res = useControlsWhileStreaming(lib, src, byteCuts);
        usedCount += res.used;
        usedEarly += res.beforeLastChunk;
        pickedCount += res.picked;
        if (!res.problem.empty()) {
            std::printf("controls-mid-stream %-34s FAIL\n    %s\n", name.c_str(), res.problem.c_str());
            ++usingFailed;
        } else if (res.used || res.picked) {
            std::printf("controls-mid-stream %-34s ok  %zu controls, %zu picks\n", name.c_str(), res.used, res.picked);
        }
    }
    std::printf("controls-mid-stream: %zu controls used mid-stream, %zu of them with more of the program still to come; "
                "%zu tabs, sections and carousel slides picked mid-stream; %d programs failed\n",
                usedCount, usedEarly, pickedCount, usingFailed);
    failed += usingFailed;

    if (std::string why = checkChatBlocks(lib); !why.empty()) {
        std::printf("chat blocks FAIL\n    %s\n", why.c_str());
        ++failed;
    } else {
        std::printf("chat blocks: FollowUpBlock taps send messages, SectionBlock follows the stream\n");
    }

    // The official interaction cases, tapped through the renderer. They come from the upstream
    // repo, so a run without them fails.
    if (argc < 2) {
        std::printf("interactions: no fixtures path given (usage: test_render_stream <spec/fixtures/1.0>)\n");
        ++failed;
    } else {
        const auto cases = interactions::findCases(argv[1]);
        LibrarySpec fixtureLib;
        std::string err;
        if (!interactions::loadFixtureLibrary(argv[1], fixtureLib, err)) {
            std::printf("interactions: can't load library.json: %s\n", err.c_str());
            return 1;
        }
        int passed = 0;
        for (const auto& dir : cases) {
            RendererDriver driver;
            std::string why;
            if (interactions::runCase(dir, fixtureLib, driver, why)) {
                ++passed;
            } else {
                std::printf("interactions %s FAIL\n    %s", dir.filename().string().c_str(), why.c_str());
            }
        }
        std::printf("interactions through the renderer: %d / %zu passed\n", passed, cases.size());
        if (cases.empty() || passed != static_cast<int>(cases.size())) ++failed;
    }
    return failed ? 1 : 0;
}
