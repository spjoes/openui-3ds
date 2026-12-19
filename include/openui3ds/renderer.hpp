#pragma once

#include "openui/runtime.hpp"
#include "openui3ds/canvas.hpp"
#include "openui3ds/image_cache.hpp"
#include "openui3ds/markdown.hpp"
#include "openui3ds/theme.hpp"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace openui3ds {

enum class BottomMode : uint8_t {
    InteractiveUI,   // the interactive components routed to the touchscreen
    StreamInspector  // the raw stream, $state and diagnostics
};

enum class DockAction : uint8_t {
    PrevDemo,
    NextDemo,
    AskAI,
    Voice,
    SignInChatGPT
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
        DockButton,
        DatePicker,   // opens the calendar overlay
        DateCell,     // a day in the calendar; extraData = "YYYY-MM-DD"
        DateNav,      // calendar month arrows; extraData = -1 or +1
        CarouselNav,  // extraData = {delta, count}; id = carousel state key
        Dismiss,      // closes the calendar or the open Modal
        Choice,       // a Chips chip or OptionCards card; extraData = {value, multiple, selected[], type}
        TableCell     // EditableTable cell, Reset or Save; id = table name, extraData = {op, row, col}
    };
    Kind kind = Kind::Button;
    Rect bounds;
    std::string id;
    std::string statementId;  // the statement that declared the component, if it has a name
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
    float contentHeightTop = 0.0f;
    float contentHeightBottom = 0.0f;
    std::vector<std::string> unknownComponents; // types drawn with the fallback box this frame
};

// Draws a Session's tree across both screens:
//   - top (400x240, stereoscopic 3D): display components (charts, metrics, tables, text)
//   - bottom (320x240, touch): interactive components (forms, inputs, sliders, buttons, tabs)
// DualScreen(top, bottom) places content explicitly.
class Renderer {
public:
    Renderer() = default;

    const Theme& theme() const { return theme_; }

    void cycleBottomMode();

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

    // D-Pad, Circle Pad, A/B and touch
    void handleInput(const InputState& input, openui::Session& session, Canvas& canvas);

    // Draws both screens (and the right-eye pass when 3D is on). tiltX/tiltY from the
    // accelerometer add a small parallax shift.
    void renderFrame(Canvas& canvas, openui::Session& session, float slider3D,
                     float tiltX = 0.0f, float tiltY = 0.0f);

    // Resets scroll and focus, e.g. when switching programs
    void resetView();

    const RenderMetrics& metrics() const { return metrics_; }

    // The tap targets drawn in the last frame, on the touchscreen in screen coordinates.
    const std::vector<InteractiveWidget>& widgets() const { return widgets_; }
    // Open tab, open section and carousel slide the user picked, by state key
    const std::unordered_map<std::string, std::string>& localSelections() const { return localTabState_; }

    // Images that failed to load from a data: URI or file (network failures aren't counted).
    std::vector<std::string> imageProblems() const { return images_.localFailures(); }

    // Free GPU textures and cancel image downloads. Call before the canvas shuts down.
    void releaseResources(Canvas& canvas) { images_.clear(canvas); }

private:
    Theme theme_;
    BottomMode bottomMode_ = BottomMode::InteractiveUI;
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
    // EditableTable working copies ({id, values}[] rows) until Save writes them to the form
    std::unordered_map<std::string, openui::Value> tableEdits_;

    // Calendar overlay opened by a DatePicker field (drawn over the bottom screen)
    struct DatePickerOverlay {
        bool open = false;
        bool range = false;
        std::string formName, fieldName, bindingState;
        openui::Value rules;
        int year = 2026, month = 1; // month being shown, 1..12
        std::string rangeStart;     // first tap of a range
    };
    DatePickerOverlay datePicker_;

    // Modal currently drawn as an overlay (found each frame), and modals with a literal
    // open=true that the user closed
    std::string activeModalId_;
    std::string activeModalBinding_;
    std::unordered_map<std::string, bool> dismissedModals_;
    UnknownComponentRenderer unknownRenderer_;
    DockCallback dockCallback_;
    RenderMetrics metrics_;
    ImageCache images_;

    // Normalized view of session.rootTree() (official OpenUI signatures -> renderer shapes).
    // Rebuilt only when the session produces a new tree.
    openui::Value cachedSourceRoot_;
    openui::Value cachedViewRoot_;
    const openui::Value& viewRoot(const openui::Session& session);

    // measureNodeHeight results for the current frame, keyed by node and everything else the
    // height depends on. Cleared at the start of every frame and whenever the view tree is
    // rebuilt. Containers measure their children before drawing them, so without this a
    // Card nested n deep is laid out 2^n times.
    using MeasureKey = std::tuple<const openui::ComponentInstance*, float, std::string, bool, bool>;
    std::map<MeasureKey, float> measureCache_;

    // Parsed Markdown by source text, so a Markdown node isn't re-parsed every frame (or
    // twice, when a Callout measures its description and then draws it). Bounded.
    std::unordered_map<std::string, std::shared_ptr<const std::vector<md::Block>>> markdownCache_;
    std::shared_ptr<const std::vector<md::Block>> parsedMarkdown(const std::string& text);

    // Component-level `visible` prop (Callout visible, Modal open) resolved against $state.
    bool isHidden(const openui::Value& node, const openui::Session& session) const;

    // Whether a node draws anything on the given screen
    bool hasContentForScreen(const openui::Value& node, const openui::Session& session,
                             bool isTopScreen, bool insideExplicitBranch = false) const;

    std::string resolveActiveTab(const openui::Value& tabsNode, const openui::Session& session) const;
    size_t resolveCarouselIndex(const openui::Value& carouselNode) const;

    // renderer_overlays.cpp: Modal and the DatePicker calendar, drawn above the page
    const openui::Value* findOpenModal(const openui::Value& node, const openui::Session& session) const;
    void renderModalOverlay(Canvas& canvas, openui::Session& session, const openui::Value& modal, bool isTopScreen);
    void renderDatePickerOverlay(Canvas& canvas, openui::Session& session, bool isTopScreen);
    void openDatePicker(const InteractiveWidget& w, openui::Session& session);
    void pickDate(const std::string& date, openui::Session& session);
    void dismissOverlay(openui::Session& session);

    // Returns the height used.
    float renderNode(Canvas& canvas, openui::Session& session, const openui::Value& node,
                     float x, float y, float maxW, float baseDepth,
                     const std::string& enclosingForm, bool collectHits,
                     bool isTopScreen, bool insideExplicitBranch = false);

    // Renders kids (Values or Value pointers) top to bottom starting at y, `gap` apart, and returns
    // the y below the last one. Children that draw nothing get no gap unless gapAfterEmpty.
    template <typename Range>
    float renderColumn(Canvas& canvas, openui::Session& session, const Range& kids, float x, float y,
                       float maxW, float baseDepth, const std::string& enclosingForm, bool collectHits,
                       bool isTopScreen, bool insideExplicitBranch, float gap, bool gapAfterEmpty = false) {
        for (const auto& kid : kids) {
            float h = renderNode(canvas, session, derefValue(kid), x, y, maxW, baseDepth, enclosingForm,
                                 collectHits, isTopScreen, insideExplicitBranch);
            if (h > 0.0f || gapAfterEmpty) y += h + gap;
        }
        return y;
    }
    static const openui::Value& derefValue(const openui::Value& v) { return v; }
    static const openui::Value& derefValue(const openui::Value* v) { return *v; }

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

    // renderer_markdown.cpp: block-level Markdown, and wrapped inline spans. Both return height.
    float renderMarkdown(Canvas& canvas, const std::string& text, float x, float y, float maxW,
                         float depth, float scale, Color color, bool isTopScreen);
    float drawSpans(Canvas& canvas, const std::vector<md::Span>& spans, float x, float y, float maxW,
                    float scale, Color color, float depth, bool isTopScreen, uint8_t extraStyle = 0);

    // Shared drawing helpers (renderer_content.cpp): wrapped text, an image fitted into a box
    // (a placeholder while it loads), and the colored round badge behind an Icon
    float drawWrapped(Canvas& canvas, const std::string& text, float x, float y, float maxW, float scale,
                      Color color, float depth, bool bold = false, size_t maxLines = 0, bool alignRight = false);
    void drawImageFit(Canvas& canvas, const std::string& src, float x, float y, float w, float h, float depth);
    void drawIconBadge(Canvas& canvas, const std::string& icon, const std::string& category,
                       const std::string& variant, float x, float y, float size, float depth);

    // renderer_layout.cpp: one card of a card block; minH stretches it to its grid row
    float renderCardItem(Canvas& canvas, openui::Session& session, const openui::Value& item,
                         float x, float y, float w, float minH, float depth,
                         const std::string& enclosingForm, bool collectHits, bool isTopScreen);
    bool cardItemHasControls(const openui::Value& item) const;
    // renderer_forms.cpp: an EditableTable's rows as edited so far
    openui::Value editableTableRows(const openui::Value& table, openui::Session& session) const;

    float measureNodeHeight(Canvas& canvas, openui::Session& session, const openui::Value& node,
                            float maxW, const std::string& enclosingForm,
                            bool isTopScreen, bool insideExplicitBranch = false);

    std::vector<std::string> wrapText(Canvas& canvas, const std::string& text, float scale, float maxW);

    void renderTopPass(Canvas& canvas, openui::Session& session, ScreenTarget target, float parallax, float slider3D);
    void renderBottomPass(Canvas& canvas, openui::Session& session);
    void renderInspector(Canvas& canvas, openui::Session& session);
    void drawBottomDock(Canvas& canvas);

    void activateWidget(const InteractiveWidget& w, openui::Session& session, Canvas& canvas, float touchX = -1.0f);
    void drawTopHeader(Canvas& canvas, const openui::Session& session, float slider3D);
    void drawBottomHeader(Canvas& canvas);
};

} // namespace openui3ds
