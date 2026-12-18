#pragma once

#include "openui/runtime.hpp"
#include "openui3ds/canvas.hpp"
#include "openui3ds/theme.hpp"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace openui3ds {

enum class BottomMode : uint8_t {
    InteractiveUI,   // Smart-routed Bottom Control Deck (Forms, Sliders, Buttons, Tabs, etc.)
    StreamInspector  // Live OpenUI Lang stream, $state store, and diagnostics
};

enum class RoutingMode : uint8_t {
    SmartDualScreen, // Top = Display/3D Stage, Bottom = Interactive Touch Control Deck (default)
    Mirror           // Legacy single-tree mirror on both screens
};

enum class DockAction : uint8_t {
    PrevDemo,
    NextDemo,
    AskAI,
    Voice,
    SignInChatGPT,
    ReplayStream,
    ToggleInspector
};

struct InteractiveWidget {
    enum class Kind : uint8_t {
        Button,
        Input,
        Select,
        Slider,
        Switch,
        Tab,
        ListItem,
        Radio,
        DockButton
    };
    Kind kind = Kind::Button;
    Rect bounds;
    std::string id;
    std::string label;
    std::string formName;
    std::string fieldName;
    std::string bindingState;
    openui::Value rules;
    openui::Value extraData; // SelectItem list, Slider min/max/step, Tab value, or DockAction int
    openui::ActionList actions;
};

using UnknownComponentRenderer = std::function<float(
    Canvas& canvas, const openui::ComponentInstance& comp,
    float x, float y, float maxW, float depth)>;

using DockCallback = std::function<void(DockAction action)>;

struct RenderMetrics {
    int nodeCount = 0;
    int interactiveCount = 0;
    float contentHeightTop = 0.0f;
    float contentHeightBottom = 0.0f;
    uint32_t lastFrameUs = 0;
    std::vector<std::string> unknownComponents; // types drawn with the fallback box this frame
};

// Reusable native Nintendo 3DS OpenUI Renderer.
// Automatically leverages the 3DS's dual screens:
//   - Top Screen (400x240, Stereoscopic 3D): Visual stage (Charts, Metrics, Tables, Headers, Text)
//   - Bottom Screen (320x240, Touchscreen): Interactive control deck (Forms, Inputs/swkbd, Sliders, Switches, Buttons, Tabs)
// Also supports explicit DualScreen(top, bottom) OpenUI components.
class Renderer {
public:
    Renderer() = default;

    void setTheme(const Theme& t) { theme_ = t; }
    const Theme& theme() const { return theme_; }

    void setBottomMode(BottomMode mode) { bottomMode_ = mode; }
    BottomMode bottomMode() const { return bottomMode_; }
    void cycleBottomMode();

    void setRoutingMode(RoutingMode mode) { routingMode_ = mode; }
    RoutingMode routingMode() const { return routingMode_; }

    void setStatusBanner(const std::string& leftText, const std::string& rightText) {
        statusLeft_ = leftText;
        statusRight_ = rightText;
    }

    void setLoadingState(bool loading, const std::string& status = "", const std::string& prompt = "") {
        loading_ = loading;
        loadingStatus_ = status;
        loadingPrompt_ = prompt;
    }

    void setUnknownComponentRenderer(UnknownComponentRenderer fn) {
        unknownRenderer_ = std::move(fn);
    }

    void setSignedInBadge(bool signedIn) { signedInChatGPT_ = signedIn; }

    void setDockCallback(DockCallback cb) {
        dockCallback_ = std::move(cb);
    }

    // Handle 3DS hardware inputs (D-Pad, Circle Pad, A/B, Touchscreen)
    void handleInput(const InputState& input, openui::Session& session, Canvas& canvas);

    // Render a complete dual-screen frame (Top Left, optional Top Right for 3D, Bottom)
    // Optional tiltX/tiltY from 3DS accelerometer/gyro add subtle holographic depth parallax.
    void renderFrame(Canvas& canvas, openui::Session& session, float slider3D,
                     float tiltX = 0.0f, float tiltY = 0.0f);

    // Reset scroll & focus (e.g. when switching to a new program)
    void resetView();

    const RenderMetrics& metrics() const { return metrics_; }

private:
    Theme theme_;
    BottomMode bottomMode_ = BottomMode::InteractiveUI;
    RoutingMode routingMode_ = RoutingMode::SmartDualScreen;
    std::string statusLeft_ = "OpenUI 3DS";
    std::string statusRight_;
    bool signedInChatGPT_ = false;
    bool loading_ = false;
    std::string loadingStatus_;
    std::string loadingPrompt_;

    float topScrollY_ = 0.0f;
    float bottomScrollY_ = 0.0f;
    int focusedIndex_ = 0;
    bool touchDragging_ = false;
    bool touchDragTargetsTop_ = false;
    float touchStartY_ = 0.0f;
    float touchStartScrollY_ = 0.0f;
    float touchTotalMove_ = 0.0f;

    std::vector<InteractiveWidget> widgets_;
    std::vector<InteractiveWidget> dockWidgets_;
    std::vector<std::pair<std::string, std::string>> extractedLinks_; // (label, url) from inline citations
    std::unordered_map<std::string, std::string> localTabState_;
    UnknownComponentRenderer unknownRenderer_;
    DockCallback dockCallback_;
    RenderMetrics metrics_;

    // Normalized view of session.rootTree() (official OpenUI signatures -> renderer shapes).
    // Rebuilt only when the session produces a new tree.
    openui::Value cachedSourceRoot_;
    openui::Value cachedViewRoot_;
    const openui::Value& viewRoot(const openui::Session& session);

    // Component-level `visible` prop (Callout visible, Modal open) resolved against $state.
    bool isHidden(const openui::Value& node, const openui::Session& session) const;

    // Smart dual-screen routing predicates
    bool hasContentForScreen(const openui::Value& node, const openui::Session& session,
                             bool isTopScreen, bool insideExplicitBranch = false) const;

    std::string resolveActiveTab(const openui::Value& tabsNode, const openui::Session& session) const;

    // Layout & rendering pass for an OpenUI Value node. Returns consumed height.
    float renderNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                     float x, float y, float maxW, float baseDepth,
                     const std::string& enclosingForm, bool collectHits,
                     bool isTopScreen, bool insideExplicitBranch = false);

    // Per-family node renderers, called by renderNode. Each returns nullopt when the node
    // isn't one of its types.
    // renderer_layout.cpp
    std::optional<float> renderLayoutNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                                          float x, float y, float maxW, float baseDepth,
                                          const std::string& enclosingForm, bool collectHits,
                                          bool isTopScreen, bool insideExplicitBranch);
    // renderer_content.cpp
    std::optional<float> renderContentNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                                           float x, float y, float maxW, float baseDepth,
                                           const std::string& enclosingForm, bool collectHits,
                                           bool isTopScreen, bool insideExplicitBranch);
    // renderer_charts.cpp
    std::optional<float> renderChartsNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                                          float x, float y, float maxW, float baseDepth,
                                          const std::string& enclosingForm, bool collectHits,
                                          bool isTopScreen, bool insideExplicitBranch);
    // renderer_forms.cpp
    std::optional<float> renderFormsNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                                         float x, float y, float maxW, float baseDepth,
                                         const std::string& enclosingForm, bool collectHits,
                                         bool isTopScreen, bool insideExplicitBranch);

    float measureNodeHeight(Canvas& canvas, openui::Session& session, const openui::Value& node,
                            float maxW, const std::string& enclosingForm,
                            bool isTopScreen, bool insideExplicitBranch = false);

    std::vector<std::string> wrapText(Canvas& canvas, const std::string& text, float scale, float maxW);

    void renderTopPass(Canvas& canvas, openui::Session& session, ScreenTarget target, float parallax, float slider3D);
    void renderBottomPass(Canvas& canvas, openui::Session& session);
    void renderInspector(Canvas& canvas, openui::Session& session);
    void drawBottomDock(Canvas& canvas, const openui::Session& session);

    void activateWidget(const InteractiveWidget& w, openui::Session& session, Canvas& canvas, float touchX = -1.0f);
    void drawTopHeader(Canvas& canvas, const openui::Session& session, float slider3D);
    void drawBottomHeader(Canvas& canvas, const openui::Session& session);
};

} // namespace openui3ds
