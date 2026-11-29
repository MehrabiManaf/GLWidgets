// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <GLWidgets/Core/Assert.hpp>
#include <GLWidgets/Charts/Chart.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>
#include <variant>

namespace glw {

namespace {

template <class... F>
struct Overloaded : F... {
    using F::operator()...;
};
template <class... F>
Overloaded(F...) -> Overloaded<F...>;

bool isInside(const Widget* widget, const Widget& subtree) {
    for (; widget; widget = widget->parent()) {
        if (widget == &subtree)
            return true;
    }
    return false;
}

} // namespace

UiHost::~UiHost() = default;

namespace {

// A tooltip's popup: its title, text and note, one under the other, wrapped past the theme's width. It tells its root
// when it goes.
class ToolTipView final : public Widget {
public:
    ToolTipView(ToolTip tip, std::function<void()> gone) : gone_(std::move(gone)) {
        setPadding({8, 5, 8, 6});
        setLayout(std::make_unique<StackLayout>(Orientation::Vertical, 4.0f));
        const auto part = [this](LocalizedText text) -> Label* {
            if (text.source.empty())
                return nullptr;
            return &add(std::make_unique<Label>(Label::Props{.text = std::move(text), .fontSize = 12, .wrap = true}));
        };
        title_ = part(std::move(tip.title));
        label_ = part(std::move(tip.text));
        note_ = part(std::move(tip.note));
    }
    void detach() { gone_ = nullptr; }

protected:
    Size measureContent(Size available) override {
        const UiContext* ui = context();
        available.width = std::min(available.width, (ui ? ui->theme.toolTip.maximumWidth : 320.0f) - padding().horizontal());
        return Widget::measureContent(available);
    }
    void paint(PaintContext& context) override {
        const ToolTipStyle& s = context.ui.theme.toolTip;
        const Rect all{0, 0, size().width, size().height};
        paintPopupBackground(context.painter, all, root() ? root()->windowRadius() : 0.0f, s.background, s.border, s.bevel);
        // the title as the text is; the text, when it has a title, a little softer; the note muted
        if (title_)
            title_->setColor(s.text);
        if (label_)
            label_->setColor(title_ ? withAlpha(s.text, 0.82f) : s.text);
        if (note_)
            note_->setColor(withAlpha(s.text, 0.58f));
    }
    void onWindowClosing() override {
        if (gone_)
            std::exchange(gone_, nullptr)();
    }

private:
    Label* title_ = nullptr;
    Label* label_ = nullptr;
    Label* note_ = nullptr;
    std::function<void()> gone_;
};

} // namespace

struct UiRoot::Dragging {
    DragRequest request;
    UiRoot* over = nullptr;             // the window it is over
    DropAction action = DropAction::None;   // what would be done with it there
    bool system = false;                // carried by the system out of its window (Wayland): its moves come from the host
};

UiRoot::UiRoot(const UiContext& context, UiHost* host) : context_(context), host_(host) {}

UiRoot::~UiRoot() {
    if (drag_) {
        // its window goes in the middle of a drag: the one it was over is told, what started it not (gone with it)
        if (UiRoot* over = liveRoot(drag_->over); over && over != this)
            over->dragLeft();
        if (DockingHost* h = context_.docking) {
            h->captureMouse(false);
            if (drag_->system)
                h->cancelSystemDrag();
        }
        drag_.reset();
    }
    hideToolTip(false);
    content_.reset();       // its widgets first, while what they may tell it (shortcuts) is whole
}

// ---- shortcuts ----

void UiRoot::addShortcuts(const void* owner, std::vector<std::shared_ptr<Action>> actions) {
    removeShortcuts(owner);
    shortcuts_.emplace_back(owner, std::move(actions));
}

void UiRoot::removeShortcuts(const void* owner) {
    std::erase_if(shortcuts_, [&](const auto& s) { return s.first == owner; });
}

// ---- tooltips ----

void UiRoot::updateToolTip() {
    // the deepest widget under the mouse with one there
    Widget* with = nullptr;
    std::optional<ToolTip> text;
    for (auto it = hovered_.rbegin(); it != hovered_.rend() && !with; ++it) {
        if ((text = (*it)->toolTipAt((*it)->mapFromRoot(mouse_))) && !text->empty())
            with = *it;
        else
            text.reset();
    }
    std::string resolved;
    if (text) {
        const Translator& t = context_.translator;
        resolved = t.resolve(text->title) + '\n' + t.resolve(text->text) + '\n' + t.resolve(text->note);
    }
    if (with == tipFor_ && resolved == tipShown_)
        return;
    hideToolTip(false);
    tipFor_ = with;
    tipText_ = std::move(text);
    tipShown_ = std::move(resolved);
    tipSuppressed_ = false;
    Scheduler* scheduler = context_.scheduler;
    if (!with || !scheduler || !host_ || capture_)
        return;
    // soon after another closed, quickly: the mouse goes along a toolbar
    const ToolTipStyle& s = context_.theme.toolTip;
    const bool soon = tipClosed_ && scheduler->now() - *tipClosed_ < std::chrono::milliseconds(600);
    tipTimer_.start(*scheduler, soon ? Duration(s.reshowDelay) : Duration(s.delay), [this] { showToolTip(); });
}

void UiRoot::showToolTip() {
    if (!tipFor_ || tip_ || tipSuppressed_ || !host_ || !tipText_ || tipShown_.empty())
        return;
    // under the mouse's pointer
    tip_ = host_->openPopup({.content = std::make_unique<ToolTipView>(*tipText_, [this] { tip_ = nullptr; }),
                             .anchor = {mouse_.x, mouse_.y, 1, 22},
                             .tooltip = true});
}

void UiRoot::hideToolTip(bool suppress) {
    tipTimer_.stop();
    if (suppress)
        tipSuppressed_ = true;
    if (UiRoot* tip = std::exchange(tip_, nullptr)) {
        static_cast<ToolTipView*>(tip->content())->detach();
        if (tip->host())
            tip->host()->closeWindow();
        if (context_.scheduler)
            tipClosed_ = context_.scheduler->now();
    }
}

// ---- content ----

void UiRoot::setContent(std::unique_ptr<Widget> content) {
    takeContent();
    if (!content)
        return;
    GLW_EXPECTS(!content->parent() && !content->uiRoot_);
    content_ = std::move(content);
    content_->setRootOfTree(this);
    invalidateLayout();
}

std::unique_ptr<Widget> UiRoot::takeContent() {
    if (!content_)
        return nullptr;
    forget(*content_);
    std::unique_ptr<Widget> content = std::move(content_);
    content->setRootOfTree(nullptr);
    invalidateLayout();
    return content;
}

void UiRoot::setSize(Size size) {
    if (size != size_) {
        size_ = size;
        invalidateLayout();
    }
}

void UiRoot::setScale(float pixelsPerDip) {
    GLW_EXPECTS(pixelsPerDip > 0);
    if (pixelsPerDip != scale_) {
        scale_ = pixelsPerDip;
        invalidatePaint();
    }
}

void UiRoot::setLayoutDirection(LayoutDirection direction) {
    const bool rtl = direction == LayoutDirection::RightToLeft;
    if (rtl != rightToLeft_) {
        rightToLeft_ = rtl;
        invalidateLayout();
    }
}

// ---- frames ----

namespace {

void tell(Widget& widget, void (*f)(Widget&)) {
    f(widget);
    for (const auto& child : widget.children())
        tell(*child, f);
}

} // namespace

void UiRoot::styleChanged() {
    if (context_.scheduler)
        context_.scheduler->styleChanged();     // the colors of states: the new ones at once
    if (content_)
        tell(*content_, [](Widget& w) { w.onStyleChanged(); });
    invalidateLayout();
}

void UiRoot::languageChanged() {
    if (content_)
        tell(*content_, [](Widget& w) { w.onLanguageChanged(); });
    invalidateLayout();
}

void UiRoot::windowClosing() {
    if (content_)
        tell(*content_, [](Widget& w) { w.onWindowClosing(); });
}

void UiRoot::invalidateLayout() {
    needsLayout_ = true;
    needsPaint_ = true;
    ++layoutGeneration_;        // every measure kept is out of date
}

void UiRoot::layout() {
    if (content_ && content_->visible()) {
        content_->measure(size_);
        arrangeInCell(*content_, {contentShift_.x, contentShift_.y, size_.width, size_.height}, rightToLeft_);
    }
    needsLayout_ = false;
    needsPaint_ = true;
}

void UiRoot::setContentArrival(std::optional<Arrival> arrival) {
    const bool same = arrival.has_value() == contentArrival_.has_value() &&
                      (!arrival || (arrival->progress == contentArrival_->progress && arrival->fromBehind == contentArrival_->fromBehind));
    if (same)
        return;
    contentArrival_ = arrival;
    invalidatePaint();
}

namespace {

// Each control has one clock and one pivot for its face, text and decorations.
void placeControl(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& widget, const Arrival& motion, Rect box, Rect panel) {
    if (box.empty() || panel.empty())
        return;
    const Point center = box.center();
    const float column = std::clamp((center.x - panel.x) / panel.width, 0.0f, 1.0f);
    const float row = std::clamp((center.y - panel.y) / panel.height, 0.0f, 1.0f);
    float order = box == panel ? 0.0f : 0.72f * row + 0.28f * column;
    if (dynamic_cast<const ToolBar*>(widget.parent())) {
        // Stable during the transition, independent of the toolbar's aspect ratio.
        // Scatter the short delays so a horizontal row does not move as one strip.
        auto seed = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&widget) >> 4);
        seed = (seed ^ (seed >> 16)) * 0x7feb352du;
        seed = (seed ^ (seed >> 15)) * 0x846ca68bu;
        seed ^= seed >> 16;
        order = static_cast<float>(seed & 0xffffu) / 65535.0f;
    }
    const float t = std::clamp((motion.progress - 0.24f * order) / 0.76f, 0.0f, 1.0f);
    if (t >= 1)
        return;
    const float e = t * t * (3 - 2 * t);
    const float left = 1 - e;
    const float arc = 4 * e * left;
    constexpr float pi = 3.14159265f;
    const float side = 2 * column - 1;
    paint::Lifted pose;
    if (motion.fromBehind) {
        // Open like a fan from the bottom centre, or surface in a wave from the lower edge.
        pose.alpha = std::min(1.0f, t * 6);
        if (motion.rising == RisingMotion::Fan) {
            pose.shift = {(panel.center().x - center.x) * 0.45f * left, 24 * left};
            pose.turn = paint::Quaternion::axisAngle({0, 0, 1}, -0.24f * side * left);
            pose.scale = 1 - 0.15f * left;
            pose.lift = -28 * left;
        } else {
            pose.shift = {0, 32 * left - 5 * arc};
            pose.turn = paint::Quaternion::axisAngle({1, 0, 0}, 0.50f * left);
            pose.lift = -45 * left + 14 * arc;
        }
    } else {
        Rect source = box;
        const auto found = motion.controls->find(&widget);
        if (found != motion.controls->end() && !found->second.empty()) {
            source = found->second;
        } else if (motion.from && !motion.from->empty()) {
            const float fit = std::min(motion.from->width / panel.width, motion.from->height / panel.height);
            const Point delta = motion.from->center() + (center - panel.center()) * fit;
            source = {delta.x - box.width * fit / 2, delta.y - box.height * fit / 2, box.width * fit, box.height * fit};
        }
        pose.shift = (source.center() - center) * left;
        pose.scale = 1 + (std::min(source.width / box.width, source.height / box.height) - 1) * left;
        switch (motion.landing) {
        case LandingMotion::Rain: {
            const float rebound = std::max(0.0f, (t - 0.80f) / 0.20f);
            pose.shift = pose.shift + Point{-14 * arc, -34 * arc - 3 * std::sin(pi * rebound)};
            pose.turn = paint::Quaternion::axisAngle({0, 0, 1}, 0.12f * arc);
            break;
        }
        case LandingMotion::FallingLeaves: {
            const float sway = std::sin(2 * pi * t) * arc;
            pose.shift = pose.shift + Point{20 * sway, -26 * arc};
            pose.turn = paint::Quaternion::axisAngle({0, 1, 0}, 0.48f * sway);
            break;
        }
        case LandingMotion::Swing:
            pose.turn = paint::Quaternion::axisAngle({1, 0, 0}, 0.65f * arc);
            break;
        case LandingMotion::Bank:
            pose.turn = paint::Quaternion::axisAngle({0, 1, 0}, 0.42f * arc);
            break;
        case LandingMotion::Gather:
            pose.shift = pose.shift + Point{24 * side * arc, -12 * arc};
            break;
        case LandingMotion::Cascade:
            pose.shift.y -= 24 * arc;
            break;
        case LandingMotion::Glide:
            break;
        }
        pose.lift = 16 * arc;
    }
    painter.placeClipped(mark, center, pose);
}

// The chart's own entrance owns all piece rotations, scatter and staggering.
// Its carrier only translates/scales the complete chart and settles early.
void placeChartCarrier(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& chart,
                       const Arrival& motion, Rect box, Rect panel, bool spatial) {
    if (box.empty() || panel.empty()) return;
    const float t = std::clamp(motion.progress / 0.45f, 0.0f, 1.0f);
    if (t >= 1) return;
    const float left = (1 - t) * (1 - t) * (1 - t);
    paint::Lifted pose;
    if (motion.fromBehind) {
        pose.shift.y = 10 * left;
        pose.scale = 1 - 0.025f * left;
        pose.lift = spatial ? -12 * left : 0;
    } else {
        Rect source = box;
        const auto found = motion.chartBounds->find(&chart);
        if (found != motion.chartBounds->end() && !found->second.empty()) {
            source = found->second;
        } else if (motion.from && !motion.from->empty()) {
            const float fit = std::min(motion.from->width / panel.width, motion.from->height / panel.height);
            const Point at = motion.from->center() + (box.center() - panel.center()) * fit;
            source = {at.x - box.width * fit / 2, at.y - box.height * fit / 2, box.width * fit, box.height * fit};
        }
        pose.shift = (source.center() - box.center()) * left;
        pose.scale = 1 + (std::min(source.width / box.width, source.height / box.height) - 1) * left;
    }
    painter.placeClipped(mark, box.center(), pose);
}

void placePlanarArrival(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, Rect area) {
    const float t = std::clamp(arrival.progress, 0.0f, 1.0f);
    if (t >= 1 || area.empty())
        return;
    const bool soft = arrival.transition == DockTransition::Soft;
    const float remaining = 1 - t;
    const float progress = soft ? 1 - remaining * remaining * remaining : 1 - remaining * remaining * remaining * remaining;
    const float fade = soft ? 0.18f : 0.09f;
    const float alphaT = std::clamp(t / fade, 0.0f, 1.0f);
    paint::Lifted pose;
    pose.alpha = alphaT * alphaT * (3 - 2 * alphaT);
    if (arrival.from && !arrival.from->empty()) {
        const float fit = std::min(arrival.from->width / area.width, arrival.from->height / area.height);
        pose.shift = (arrival.from->center() - area.center()) * (1 - progress);
        pose.scale = fit + (1 - fit) * progress;
    } else if (soft) {
        pose.shift.y = (arrival.fromBehind ? 18.0f : -14.0f) * (1 - progress);
        pose.scale = arrival.fromBehind ? 0.97f + 0.03f * progress : 0.98f + 0.02f * progress;
        pose.scale += 0.025f * std::sin(3.14159265f * progress) * progress;
    } else {
        pose.shift.x = (arrival.fromBehind ? -14.0f : 14.0f) * (1 - progress);
    }
    painter.placeClipped(mark, area.center(), pose);
}

// What was drawn since `mark` arriving as `arrival` says, in `area` (the target's dips).
void paintArriving(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, const Rect& area) {
    if (arrival.transition != DockTransition::Standard) {
        placePlanarArrival(painter, mark, arrival, area);
        return;
    }
    if ((arrival.fromBehind && arrival.rising == RisingMotion::Bank) || (!arrival.fromBehind && arrival.landing == LandingMotion::Bank)) {
        Point direction{0, 1};
        if (arrival.hinge == paint::Edge::Left || arrival.hinge == paint::Edge::Right)
            direction = {arrival.hinge == paint::Edge::Left ? 1.0f : -1.0f, 0};
        else if (arrival.hinge == paint::Edge::Bottom)
            direction = {0, -1};
        painter.bankIn(mark, arrival.progress, area, direction, arrival.from);
    } else if (arrival.fromBehind) {
        if (arrival.rising == RisingMotion::Pop)
            painter.popIn(mark, arrival.progress, area);
        else if (arrival.rising == RisingMotion::Turn)
            painter.turnIn(mark, arrival.progress, area);
        else if (arrival.rising == RisingMotion::Unfold)
            painter.unfoldIn(mark, arrival.progress, area, arrival.hinge);
        else
            painter.riseIn(mark, arrival.progress, area);
    } else if (arrival.landing == LandingMotion::Rain || arrival.landing == LandingMotion::FallingLeaves) {
        using Path = paint::Painter::FallPath;
        const Rect& source = arrival.from && !arrival.from->empty() ? *arrival.from : area;
        painter.arriveFrom(mark, arrival.progress, area, source, arrival.landing == LandingMotion::Rain ? Path::Rain : Path::FallingLeaves);
    } else if (arrival.landing == LandingMotion::Glide) {
        painter.glideIn(mark, arrival.progress, area, arrival.from.value_or(area));
    } else if (arrival.from && arrival.landing == LandingMotion::Swing) {
        painter.swingIn(mark, arrival.progress, area, *arrival.from);
    } else if (arrival.from && arrival.landing == LandingMotion::Gather) {
        painter.gatherIn(mark, arrival.progress, area, *arrival.from);
    } else {
        // (from somewhere: moving together, drawn in their order; from nowhere: falling through one another)
        painter.setDepthTest(!arrival.from);
        painter.fallIn(mark, arrival.progress, area, arrival.from);
    }
}

} // namespace

void UiRoot::setContentShift(Point shift) {
    if (shift == contentShift_)
        return;
    contentShift_ = shift;
    // placed again where it is (its measure is kept)
    needsLayout_ = true;
    needsPaint_ = true;
}

void UiRoot::paint(paint::DrawList& list) {
    if (needsLayout_)
        layout();
    list.clear();
    paint::Painter painter(list, {0, 0, size_.width, size_.height}, scale_);
    // the theme's raised controls as bricks (a style's that has them), seen from its camera
    painter.setReliefBricks(context_.theme.reliefBricks);
    painter.setGlassReliefs(context_.theme.glassReliefs);
    if (context_.theme.cameraDistance > 0)
        painter.setCamera({{size_.width / 2, size_.height / 2, context_.theme.cameraDistance * std::max(size_.width, size_.height)}});
    PaintContext context{painter, context_};
    if (content_) {
        // what arrives, after the rest: over it, as it comes (from wherever it comes, nothing cut)
        std::vector<Later> later;
        const paint::Painter::Mark arriving = contentArrival_ ? painter.mark() : paint::Painter::Mark{};
        paintTree(*content_, context, {0, 0, size_.width, size_.height}, &later);
        if (contentArrival_)
            paintArriving(painter, arriving, *contentArrival_, {0, 0, size_.width, size_.height});
        const bool backgroundDepth = list.depth;
        if (!later.empty()) {
            std::stable_sort(later.begin(), later.end(), [](const Later& a, const Later& b) { return a.sequence < b.sequence; });
            // Keep a batch boundary even when foreground and background share a texture.
            list.foregroundStart = painter.mark().commands;
        }
        for (const Later& l : later) {
            std::vector<Later> charts;
            painter.pushTransform(l.transform);
            paintTree(*l.widget, context, {-1e6f, -1e6f, 2e6f, 2e6f}, nullptr, nullptr, {}, &charts);
            painter.popTransform();
            for (const Later& chart : charts) {
                const auto mark = painter.mark();
                painter.pushTransform(chart.transform);
                const Rect box = painter.transform().map(chart.widget->bounds_);
                paintTree(*chart.widget, context, {-1e6f, -1e6f, 2e6f, 2e6f}, nullptr, nullptr, chart.panel,
                          nullptr, &*chart.chartCarrier);
                painter.popTransform();
                placeChartCarrier(painter, mark, *chart.widget, *chart.chartCarrier, box, chart.panel,
                                  context_.theme.reliefBricks.has_value());
            }
        }
        // A landing can disable depth for itself; retain a chart's background depth.
        list.depth = list.depth || backgroundDepth;
    }
    if (overlay_)
        painter.fillRect({0, 0, size_.width, size_.height}, *overlay_);
    needsPaint_ = false;
}

void UiRoot::setOverlay(std::optional<Color> color) {
    if (color == overlay_)
        return;
    overlay_ = color;
    invalidatePaint();
}

void UiRoot::paintTree(Widget& widget, PaintContext& context, const Rect& visible, std::vector<Later>* later, const Arrival* controls,
                       Rect panel, std::vector<Later>* charts, const Arrival* chartCarrier) {
    // what paints a little out of its bounds (a focus ring, a shadow) is painted while that may show
    constexpr float overhang = 24;
    if ((!widget.visible_ && !(widget.parent_ && widget.parent_->paintsHiddenChild(widget))) ||
        !widget.bounds_.inflated(overhang).intersects(visible))
        return;
    paint::Painter& painter = context.painter;
    if (!widget.visible_)
        later = nullptr;    // the departing background page stays in the ordinary paint pass
    auto arrival = widget.parent_ ? widget.parent_->childArrival(widget) : std::nullopt;
    if (!arrival)
        arrival = widget.arrival();
    if (!charts && chartCarrier && dynamic_cast<Chart*>(&widget))
        arrival.reset(); // the deferred chart pass already has its rigid carrier
    if (later && arrival) {
        later->push_back({&widget, painter.transform(), arrival->sequence, {}, {}});
        return;
    }
    // arriving: all of what it paints falls in (Painter::fallIn), its bricks tested by depth as they pass one another; or
    // rises from behind (Painter::riseIn), drawn over what is already there as they come (not hidden behind it)
    const Rect box = painter.transform().map(widget.bounds_);
    if (arrival && arrival->controls) {
        controls = &*arrival;
        panel = box;
    }
    if (arrival && arrival->chartBounds) {
        chartCarrier = &*arrival;
        panel = box;
    }
    if (charts && chartCarrier && dynamic_cast<Chart*>(&widget)) {
        charts->push_back({&widget, painter.transform(), chartCarrier->sequence, *chartCarrier, panel});
        return;
    }
    // A label belongs to the face that paints it (button, tab, checkbox). Containers
    // paint their own background and overlay separately so their controls can travel independently.
    const bool onePiece = controls && std::all_of(widget.children_.begin(), widget.children_.end(), [](const auto& child) {
        return dynamic_cast<const Label*>(child.get()) != nullptr;
    });
    const paint::Painter::Mark mark = arrival || controls ? painter.mark() : paint::Painter::Mark{};
    painter.pushTransform({1, {widget.bounds_.x, widget.bounds_.y}});
    widget.paint(context);
    if (controls && !onePiece)
        placeControl(painter, mark, widget, *controls, box, panel);
    // what shows of it, in its coordinates: for its children
    Rect inside{visible.x - widget.bounds_.x, visible.y - widget.bounds_.y, visible.width, visible.height};
    if (widget.clipsChildren_) {
        painter.pushClip(widget.childrenClip());
        inside = inside.intersected(widget.childrenClip());
    }
    // its children zoomed and panned (a canvas): what shows of it, in their coordinates
    const paint::Transform transform = widget.childrenTransform();
    const bool transformed = !transform.identity();
    if (transformed) {
        painter.pushTransform(transform);
        inside = transform.unmap(inside);
    }
    for (const auto& child : widget.children_) {
        // moved in space (a style's motion): what it paints, placed
        const bool painting = child->visible_ || widget.paintsHiddenChild(*child);
        const auto lifted = painting ? widget.childLifted(*child) : std::nullopt;
        const paint::Painter::Mark childMark = lifted ? painter.mark() : paint::Painter::Mark{};
        if (const std::optional<Rect> cut = widget.childClip(*child)) {
            painter.pushClip(*cut);
            paintTree(*child, context, inside.intersected(*cut), later, onePiece ? nullptr : controls, panel, charts, chartCarrier);
            painter.popClip();
        } else {
            paintTree(*child, context, inside, later, onePiece ? nullptr : controls, panel, charts, chartCarrier);
        }
        if (lifted)
            painter.place(childMark, painter.transform().map(child->bounds_.center()), *lifted);
    }
    if (transformed)
        painter.popTransform();
    if (widget.clipsChildren_)
        painter.popClip();
    const auto overlay = controls && !onePiece ? painter.mark() : mark;
    widget.paintOver(context);
    painter.popTransform();
    if (controls)
        placeControl(painter, overlay, widget, *controls, box, panel);
    else if (arrival)
        paintArriving(painter, mark, *arrival, box);
}

// ---- finding widgets ----

Widget* UiRoot::hit(Widget& widget, Point point) {
    if (!widget.visible_ || !widget.bounds_.contains(point))
        return nullptr;
    const Point local{point.x - widget.bounds_.x, point.y - widget.bounds_.y};
    // the last child is painted last, over the others: it is asked first; none where they are cut away
    if (!widget.clipsChildren_ || widget.childrenClip().contains(local)) {
        const Point inner = widget.childrenTransform().unmap(local);
        for (auto it = widget.children_.rbegin(); it != widget.children_.rend(); ++it) {
            if (const std::optional<Rect> cut = widget.childClip(**it); cut && !cut->contains(inner))
                continue;
            if (Widget* found = hit(**it, inner))
                return found;
        }
    }
    return widget.hitTestVisible_ ? &widget : nullptr;
}

Widget* UiRoot::widgetAt(Point point) const {
    return content_ ? hit(*content_, point) : nullptr;
}

platform::HitArea UiRoot::windowHitTest(Point point) const {
    if (!content_)
        return platform::HitArea::Client;
    if (const auto area = content_->frameHitArea(content_->mapFromRoot(point)))
        return *area;
    const Widget* widget = widgetAt(point);
    return widget ? widget->windowArea_ : platform::HitArea::Client;
}

std::vector<Widget*> UiRoot::pathTo(Widget* target) const {
    std::vector<Widget*> path;
    for (Widget* w = target; w; w = w->parent_)
        path.push_back(w);
    std::reverse(path.begin(), path.end());
    // a disabled widget, and what is in it, gets nothing
    const auto disabled = std::find_if(path.begin(), path.end(), [](const Widget* w) { return !w->enabled_; });
    path.erase(disabled, path.end());
    return path;
}

// ---- events ----

void UiRoot::defer(std::function<void()> call) {
    if (dispatching_ > 0)
        deferred_.push_back(std::move(call));
    else
        call();
}

void UiRoot::dispatch(const platform::Event& event) {
    ++dispatching_;
    std::visit(Overloaded{
                   [&](const platform::WindowResized& e) { setSize(e.size); },
                   [&](const platform::WindowScaleChanged& e) { setScale(e.scale); },
                   [&](const platform::WindowExposed&) { invalidatePaint(); },
                   [&](const platform::WindowStateChanged&) { invalidatePaint(); },
                   [&](const platform::WindowFocusChanged& e) {
                       if (!e.focused && drag_ && !drag_->system)
                           endDrag(nullptr, {}, false);
                       if (!e.focused) {    // the buttons are let go somewhere else
                           capture_ = nullptr;
                           buttonsDown_ = 0;
                       }
                       invalidatePaint();
                   },
                   [&](const platform::MouseCrossed& e) {
                       if (!e.entered && !capture_)
                           updateHover(nullptr);
                   },
                   [&](const platform::MouseMoved& e) {
                       mouseMoved(e.position);
                       updateCursor();
                   },
                   [&](const platform::MouseButtonChanged& e) {
                       mouseButton(e);
                       updateCursor();
                   },
                   [&](const platform::MouseWheelScrolled& e) {
                       if (drag_)
                           return;
                       hideToolTip(true);
                       MouseEvent wheel{MouseEventType::Wheel, {}, platform::MouseButton::Left, 0, e.delta, modifiers_};
                       wheel.wheelPrecise = e.precise;
                       route(capture_ ? capture_ : widgetAt(e.position), wheel, e.position);
                   },
                   [&](const platform::KeyChanged& e) {
                       modifiers_ = e.modifiers;
                       if (drag_) {
                           // Escape cancels it; Ctrl or Shift may change what a target would do
                           if (e.pressed && e.key == platform::Key::Escape)
                               endDrag(nullptr, {}, false);
                           else if (!drag_->system)
                               dragTo(mouse_);
                           updateCursor();
                           return;
                       }
                       if (e.pressed)
                           hideToolTip(true);
                       KeyEvent key{e.key, e.modifiers, e.pressed, e.repeat};
                       routeKey(key);
                       // not taken: a shortcut
                       if (!key.handled && e.pressed) {
                           for (const auto& [owner, actions] : std::vector(shortcuts_)) {
                               for (const std::shared_ptr<Action>& action : actions) {
                                   if (!key.handled && action->enabled() && action->shortcut().matches(e.key, e.modifiers)) {
                                       key.handled = true;
                                       action->trigger();
                                   }
                               }
                           }
                       }
                       // Tab moves the focus when the focused widget does not take it
                       if (!key.handled && e.pressed && e.key == platform::Key::Tab)
                           focusNext(platform::hasAny(e.modifiers, platform::KeyModifiers::Shift));
                   },
                   [&](const platform::TextInput& e) {
                       TextEvent text{e.text, false, 0};
                       routeText(text);
                   },
                   // (a drag the system carries: the application's, for docking)
                   [&](const platform::DragMoved&) {},
                   [&](const platform::DragLeft&) {},
                   [&](const platform::DragDropped&) {},
                   [&](const platform::DragEnded&) {},
                   [&](const platform::TextComposition& e) {
                       TextEvent text{e.text, true, e.cursor};
                       routeText(text);
                   },
                   [](const auto&) {},
               },
               event);
    // what the handlers left for after the event, which may add more
    if (--dispatching_ == 0)
        runDeferred();
}

Widget* UiRoot::route(Widget* target, MouseEvent& event, Point point) {
    const std::vector<Widget*> path = pathTo(target);
    for (Widget* w : path) {
        event.position = w->mapFromRoot(point);
        w->onPreviewMouse(event);
        if (event.handled)
            return w;
    }
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        event.position = (*it)->mapFromRoot(point);
        (*it)->onMouse(event);
        if (event.handled)
            return *it;
    }
    return nullptr;
}

void UiRoot::routeKey(KeyEvent& event) {
    const std::vector<Widget*> path = pathTo(focus_ ? focus_ : content_.get());
    for (Widget* w : path) {
        w->onPreviewKey(event);
        if (event.handled)
            return;
    }
    for (auto it = path.rbegin(); it != path.rend() && !event.handled; ++it)
        (*it)->onKey(event);
}

void UiRoot::routeText(TextEvent& event) {
    const std::vector<Widget*> path = pathTo(focus_ ? focus_ : content_.get());
    for (auto it = path.rbegin(); it != path.rend() && !event.handled; ++it)
        (*it)->onText(event);
}

void UiRoot::mouseMoved(Point point) {
    mouse_ = point;
    if (drag_) {
        dragTo(point);
        return;
    }
    Widget* target = widgetAt(point);
    updateHover(target);
    MouseEvent move{MouseEventType::Move, {}, platform::MouseButton::Left, 0, {}, modifiers_};
    if (capture_) {
        move.position = capture_->mapFromRoot(point);
        capture_->onMouse(move);
    } else {
        route(target, move, point);
    }
}

void UiRoot::mouseButton(const platform::MouseButtonChanged& e) {
    mouse_ = e.position;
    if (e.pressed)
        hideToolTip(true);
    MouseEvent event{e.pressed ? MouseEventType::Press : MouseEventType::Release, {}, e.button, e.clicks, {}, modifiers_};
    if (drag_) {
        // another button: nothing; all of them let go: dropped where the mouse is (the system's tells where itself)
        buttonsDown_ = std::max(0, buttonsDown_ + (e.pressed ? 1 : -1));
        if (buttonsDown_ == 0 && !drag_->system) {
            const auto [over, at] = dragPlace(e.position);
            endDrag(over, at, true);
        }
        return;
    }
    if (e.pressed) {
        ++buttonsDown_;
        if (capture_) {     // another button while one is down: to the same widget
            event.position = capture_->mapFromRoot(e.position);
            capture_->onMouse(event);
            return;
        }
        Widget* target = widgetAt(e.position);
        updateHover(target);
        // the focus goes to what was pressed, or to the nearest of its ancestors that takes it; none has it otherwise
        Widget* focusable = target;
        while (focusable && !(focusable->focusable_ && focusable->enabledInTree()))
            focusable = focusable->parent_;
        setFocus(focusable);
        if (Widget* handler = route(target, event, e.position))
            capture_ = handler;
        return;
    }

    buttonsDown_ = std::max(0, buttonsDown_ - 1);
    if (Widget* captured = capture_) {
        if (buttonsDown_ == 0)
            capture_ = nullptr;
        event.position = captured->mapFromRoot(e.position);
        captured->onMouse(event);
    } else {
        route(widgetAt(e.position), event, e.position);
    }
    if (!capture_)
        updateHover(widgetAt(e.position));
}

namespace {

std::optional<platform::Cursor> edgeCursor(platform::HitArea area) {
    using platform::Cursor;
    using platform::HitArea;
    switch (area) {
    case HitArea::ResizeLeft:
    case HitArea::ResizeRight: return Cursor::ResizeHorizontal;
    case HitArea::ResizeTop:
    case HitArea::ResizeBottom: return Cursor::ResizeVertical;
    case HitArea::ResizeTopLeft:
    case HitArea::ResizeBottomRight: return Cursor::ResizeDiagonal;
    case HitArea::ResizeTopRight:
    case HitArea::ResizeBottomLeft: return Cursor::ResizeAntiDiagonal;
    default: return std::nullopt;
    }
}

} // namespace

void UiRoot::updateCursor() {
    if (drag_) {
        // whether it would be taken where it is, and what would be done with it there
        switch (drag_->action) {
        case DropAction::None: cursor_ = platform::Cursor::NotAllowed; break;
        case DropAction::Copy: cursor_ = platform::Cursor::DragCopy; break;
        case DropAction::Move: cursor_ = platform::Cursor::DragMove; break;
        case DropAction::Link: cursor_ = platform::Cursor::DragLink; break;
        }
        if (host_)
            host_->setCursor(cursor_);
        return;
    }
    std::optional<platform::Cursor> shape;
    // what has the mouse, wherever it is; or the window's edge; or what is under the mouse (what is enabled of it)
    Widget* from = capture_;
    if (!from && content_) {
        if (const auto area = content_->frameHitArea(content_->mapFromRoot(mouse_)))
            shape = edgeCursor(*area);
        if (!shape && !hovered_.empty())
            from = hovered_.back();
    }
    for (Widget* w = from; w && !shape; w = w->parent_)
        shape = w->cursorAt(w->mapFromRoot(mouse_));
    cursor_ = shape.value_or(platform::Cursor::Arrow);
    // told each time: another window may have shown another shape meanwhile (the platform keeps what it shows)
    if (host_)
        host_->setCursor(cursor_);
}

void UiRoot::captureMouse(Widget& widget) {
    if (buttonsDown_ > 0 && widget.root() == this)
        capture_ = &widget;
}

void UiRoot::releaseMouse() {
    capture_ = nullptr;
    buttonsDown_ = 0;
}

// ---- drag and drop ----

bool UiRoot::startDrag(DragRequest request) {
    if (buttonsDown_ == 0 || drag_)
        return false;
    hideToolTip(true);
    capture_ = nullptr;
    drag_ = std::make_unique<Dragging>();
    drag_->request = std::move(request);
    if (DockingHost* h = context_.docking)
        h->captureMouse(true);
    dragTo(mouse_);
    updateCursor();
    return true;
}

UiRoot* UiRoot::liveRoot(const UiRoot* root) const {
    if (!root)
        return nullptr;
    if (root == this)
        return const_cast<UiRoot*>(this);
    DockingHost* h = context_.docking;
    if (!h || h->closing(*root))
        return nullptr;
    for (UiRoot* r : h->windows()) {
        if (r == root)
            return r;
    }
    return nullptr;
}

std::pair<UiRoot*, Point> UiRoot::dragPlace(Point point) const {
    const bool inside = Rect{0, 0, size_.width, size_.height}.contains(point);
    DockingHost* h = context_.docking;
    if (h && h->placesWindows()) {
        // the window in front there, which may be another, over this one
        const DockingHost::Hit hit = h->windowAt(h->toScreen(*this, point));
        return {hit.root, hit.point};
    }
    return {inside ? const_cast<UiRoot*>(this) : nullptr, point};
}

void UiRoot::dragTo(Point point) {
    if (!drag_ || drag_->system)
        return;
    const auto [over, at] = dragPlace(point);
    DockingHost* h = context_.docking;
    if (!over && h && !h->placesWindows()) {
        // out of its window, where the system carries drags between windows: the system's from now on
        UiRoot* self = this;
        if (h->startSystemDrag(*this, {.moved = [self](const UiRoot* r, Point p) { self->systemDragMoved(r, p); },
                                       .ended = [self](const UiRoot* r, Point p) { self->systemDragEnded(r, p); }})) {
            drag_->system = true;
            dragOver(nullptr, {});
            return;
        }
    }
    dragOver(over, at);
}

void UiRoot::dragOver(UiRoot* over, Point at) {
    Dragging& d = *drag_;
    if (d.over != over) {
        if (UiRoot* left = liveRoot(d.over))
            left->dragLeft();
        d.over = over;
    }
    d.action = over ? over->dragOverAt(d.request.data, at, modifiers_) : DropAction::None;
    updateCursor();
}

void UiRoot::endDrag(UiRoot* over, Point at, bool drop) {
    const std::unique_ptr<Dragging> d = std::move(drag_);
    DropAction action = DropAction::None;
    if (drop && over)
        action = over->dropAt(d->request.data, at, modifiers_);
    if (UiRoot* last = liveRoot(d->over))
        last->dragLeft();
    if (DockingHost* h = context_.docking) {
        h->captureMouse(false);
        if (d->system && !drop)
            h->cancelSystemDrag();
    }
    capture_ = nullptr;
    if (d->request.finished)
        defer([finished = d->request.finished, action] { finished(action); });
    updateCursor();
    if (!drop || !over)
        return;
    // the widget under the mouse, now that nothing is dragged
    if (over == this)
        updateHover(widgetAt(at));
}

void UiRoot::systemDragMoved(const UiRoot* over, Point at) {
    if (drag_ && drag_->system)
        dragOver(liveRoot(over), at);
}

void UiRoot::systemDragEnded(const UiRoot* over, Point at) {
    if (!drag_ || !drag_->system)
        return;
    releaseMouse();         // (the system had the mouse: its window was not told it was let go)
    ++dispatching_;
    endDrag(liveRoot(over), at, true);
    if (--dispatching_ == 0)
        runDeferred();
}

DropAction UiRoot::dragOverAt(const DragData& data, Point at, platform::KeyModifiers modifiers) {
    ++dispatching_;
    Widget* target = nullptr;
    DropAction action = DropAction::None;
    for (Widget* w = widgetAt(at); w; w = w->parent_) {
        if (!w->enabledInTree())
            continue;
        action = w->onDragOver(DragEvent{data, w->mapFromRoot(at), modifiers});
        if (action != DropAction::None) {
            target = w;
            break;
        }
    }
    if (target != dropTarget_) {
        if (Widget* left = std::exchange(dropTarget_, target))
            left->onDragLeave();
    }
    if (--dispatching_ == 0)
        runDeferred();
    return action;
}

void UiRoot::dragLeft() {
    ++dispatching_;
    if (Widget* left = std::exchange(dropTarget_, nullptr))
        left->onDragLeave();
    if (--dispatching_ == 0)
        runDeferred();
}

DropAction UiRoot::dropAt(const DragData& data, Point at, platform::KeyModifiers modifiers) {
    ++dispatching_;
    DropAction action = dragOverAt(data, at, modifiers);
    if (Widget* target = dropTarget_)
        action = target->onDrop(DragEvent{data, target->mapFromRoot(at), modifiers});
    dragLeft();
    if (--dispatching_ == 0)
        runDeferred();
    return action;
}

void UiRoot::updateHover(Widget* target) {
    std::vector<Widget*> path = target ? pathTo(target) : std::vector<Widget*>{};
    // what the mouse left, from the deepest; then what it entered, from the root down
    for (auto it = hovered_.rbegin(); it != hovered_.rend(); ++it) {
        if (std::find(path.begin(), path.end(), *it) == path.end()) {
            (*it)->hovered_ = false;
            (*it)->onHoverChanged(false);
        }
    }
    for (Widget* w : path) {
        if (!w->hovered_) {
            w->hovered_ = true;
            w->onHoverChanged(true);
        }
    }
    hovered_ = std::move(path);
    updateToolTip();
}

// ---- focus ----

void UiRoot::setFocus(Widget* widget) {
    if (widget == focus_)
        return;
    GLW_EXPECTS(!widget || widget->root() == this);
    Widget* previous = std::exchange(focus_, widget);
    // what the widgets told do that removes widgets waits until they all are told
    ++dispatching_;
    if (previous)
        previous->onFocusChanged(false);
    if (focus_)
        focus_->onFocusChanged(true);
    // the subtrees it left (from the deepest), then those it came into
    std::vector<Widget*> before, after;
    for (Widget* w = previous; w; w = w->parent_)
        before.push_back(w);
    for (Widget* w = focus_; w; w = w->parent_)
        after.push_back(w);
    for (Widget* w : before) {
        if (std::find(after.begin(), after.end(), w) == after.end())
            w->onFocusWithinChanged(false);
    }
    for (Widget* w : after) {
        if (std::find(before.begin(), before.end(), w) == before.end())
            w->onFocusWithinChanged(true);
    }
    invalidatePaint();
    if (--dispatching_ == 0)
        runDeferred();
}

void UiRoot::runDeferred() {
    while (!deferred_.empty()) {
        auto calls = std::exchange(deferred_, {});
        for (auto& call : calls)
            call();
    }
}

void UiRoot::focusNext(bool backwards) {
    std::vector<Widget*> candidates;
    const auto collect = [&](auto& self, Widget& w) -> void {
        if (!w.visible_ || !w.enabled_)
            return;
        if (w.focusable_)
            candidates.push_back(&w);
        for (const auto& child : w.children_)
            self(self, *child);
    };
    if (content_)
        collect(collect, *content_);
    if (candidates.empty())
        return;
    const auto it = std::find(candidates.begin(), candidates.end(), focus_);
    const auto n = static_cast<std::ptrdiff_t>(candidates.size());
    std::ptrdiff_t index = 0;
    if (it == candidates.end())
        index = backwards ? n - 1 : 0;
    else
        index = ((it - candidates.begin()) + (backwards ? n - 1 : 1)) % n;
    setFocus(candidates[static_cast<std::size_t>(index)]);
    // reached by the keyboard: it may be scrolled out of view
    focus_->scrollIntoView();
}

void UiRoot::forget(Widget& subtree) {
    if (isInside(tipFor_, subtree)) {
        hideToolTip(false);
        tipFor_ = nullptr;
        tipText_.reset();
        tipShown_.clear();
    }
    if (isInside(focus_, subtree)) {
        Widget* previous = std::exchange(focus_, nullptr);
        previous->onFocusChanged(false);
    }
    if (isInside(capture_, subtree)) {
        capture_ = nullptr;
        buttonsDown_ = 0;
    }
    if (isInside(dropTarget_, subtree))
        dropTarget_ = nullptr;
    std::erase_if(hovered_, [&](Widget* w) {
        if (!isInside(w, subtree))
            return false;
        w->hovered_ = false;
        w->onHoverChanged(false);
        return true;
    });
    invalidateLayout();
}

} // namespace glw
