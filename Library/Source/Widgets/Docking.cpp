// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Docking.hpp>

#include "DockMotion.hpp"
#include "MotionTiming.hpp"

#include "Widgets/Json.hpp"
#include "Widgets/TabPaint.hpp"

#include <GLWidgets/Charts/Chart.hpp>
#include <GLWidgets/Core/Assert.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/ScrollBar.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Menu.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>

#include <algorithm>
#include <atomic>
#include <random>
#include <unordered_map>
#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

namespace glw {

// A dock area and the areas of its floating windows: what a tab of one may be dragged to.
struct DockGroup {
    DockArea* home = nullptr;               // where floating windows go above (none once no area is left for it)
    std::vector<DockArea*> areas;           // with the floating windows' and, for Global, every window's
    DockingHost* host = nullptr;            // the last one the areas were shown with
    std::optional<LandingMotion> landing;
    std::optional<RisingMotion> rising;
    // Where a floating panel was docked (DockArea::rememberPlace), by its id: in a stack with `stackmate` at `index`; or
    // on `side` of the stack of `beside` (or of the center), with `share` of their room.
    struct Place {
        std::string stackmate;
        std::size_t index = 0;
        std::string beside;
        bool besideCenter = false;
        DockSide side = DockSide::End;
        float share = 0.3f;
        float stretch = 0;      // its stretch, where its split stayed (with others): all of it as it was again
        std::size_t siblingDepth = 0;  // from the anchor panel to the pane next to this one
        bool tabBarHidden = false;
    };
    std::map<std::string, Place, std::less<>> places;
};

namespace {

constexpr float dragThreshold = 6;      // dips the mouse moves with a tab before it is dragged
constexpr float pageDropHeight = 12;

float tabDropDepth(const Theme& theme, float offset) {
    return theme.reliefBricks ? -offset / pageDropHeight : 0.0f;
}
constexpr Size centerMinimum{160, 100}; // what an area's center keeps at least
constexpr float draggedOpacity = 0.6f;  // of a window dragged by its only tab
constexpr float tearReach = 24;         // dips above and below a stack's tab bar where a tab dragged from it stays in it
constexpr float wheelStep = 40;         // dips the tabs scroll by a step of the wheel
constexpr float thumbZone = 7;          // dips along the bottom of a tab bar where a press is on its scroll bar
constexpr float titleGrip = 28;         // dips after the tabs of a floating window's title, always there to drag it by

// A tab of a stack: its title, a × when the panel can be closed. Pressed, it shows its panel; dragged, it moves it.
class DockTab final : public Widget {
public:
    DockTab(DockTabs& owner, std::size_t index, const LocalizedText& title, bool closable, bool active)
        : owner_(owner), index_(index), closable_(closable), active_(active) {
        setPadding({10, 0, closable ? 28.0f : 10.0f, 0});
        setClipsChildren(true);
        // as wide as its title, between the style's widths: a longer one is cut with …
        setMinimumSize({owner.style().tabMinimumWidth, 0});
        setMaximumSize({owner.style().tabMaximumWidth, unbounded});
        label_ = &add(std::make_unique<Label>(Label::Props{.text = title, .elide = true}));
        label_->setAlignment(Alignment::Start, Alignment::Center);
    }

    std::optional<Arrival> arrival() const override { return owner_.tabArrival(index_); }

    // The panel it is the tab of: what the row knows it by when the tabs are made again.
    const std::string& panelId() const { return owner_.panelId(index_); }
    float dropOffset() const { return active_ ? owner_.pageDropOffset() : 0; }

    void setActive(bool active) {
        active_ = active;
        invalidatePaint();
    }

protected:
    Size measureContent(Size available) override {
        label_->setVisible(!owner_.compactToolbarHeader());
        if (owner_.compactToolbarHeader()) {
            setToolTip(owner_.panelTitle(index_));
            return {12, owner_.style().tabHeight};
        }
        const Size text = Widget::measureContent(available);
        return {text.width, std::max(text.height, owner_.style().tabHeight)};
    }

    void paint(PaintContext& context) override {
        const DockStyle& s = owner_.style();
        const VisualState state{.hovered = hovered(), .pressed = pressed_ && hovered()};
        if (tabDropDepth(context.ui.theme, dropOffset()) > 0)
            dropMark_ = context.painter.mark();
        if (owner_.compactToolbarHeader()) {
            const auto color = hovered() ? s.text : s.mutedText;
            for (float offset : {-2.0f, 2.0f})
                context.painter.drawLine({size().width / 2 + offset, 9}, {size().width / 2 + offset, size().height - 9}, 1, color);
            return;
        }
        if (active_ && s.tabsJoined && s.islandBevel.relief > 0 && owner_.tabArrival(index_)) {
            // While the tab is in flight it paints its face, normally joined to the stack.
            const Rect face{0, tabs::selectedTabTop, size().width, size().height - tabs::selectedTabTop};
            paintRaised(context.painter, face, s.tabRadius, tabs::surfaceStyle(owner_, s).background, {0, 0, 0, 0}, s.islandBevel);
        } else if (active_ && s.islandBevel.relief <= 0) {
            tabs::paintTab(context, tabs::surfaceStyle(owner_, s), size(), true, state);
        } else {
            tabs::paintTab(context, s, size(), active_, state);
        }
        label_->setColor(active_ || hovered() ? s.text : s.mutedText);
        if (closable_ && (hovered() || active_))
            tabs::paintClose(context, s, closeRect(), closeHovered_);
    }

    void paintOver(PaintContext& context) override {
        const float depth = tabDropDepth(context.ui.theme, dropOffset());
        if (depth > 0)
            tabs::placeDroppingTab(context.painter, dropMark_, {size().width / 2, size().height / 2}, depth);
    }

    // What can be done with its panel: floated (or docked again), its stack's tab bar hidden (a stack of one panel,
    // docked), closed.
    void showTabMenu(Point at) {
        DockArea* area = owner_.area();
        if (!area)
            return;
        DockTabs* owner = &owner_;
        const std::string id = owner_.panelId(index_);
        std::vector<MenuItem> items;
        const UiContext* ui = context();
        const bool fixed = area->centerFixed() && area->centerStack() == &owner_;
        if (ui && ui->docking && !fixed)
            items.push_back({.text = area->floating() ? tr("Dock") : tr("Float"), .onTriggered = [area, id] { area->toggleFloating(id); }});
        items.push_back({.text = tr("Hide the tab bar"),
                         .onTriggered = [owner] { owner->setTabBarHidden(true); },
                         .enabled = owner_.count() == 1 && !area->floating()});
        if (closable_) {
            items.push_back(MenuItem::separatorItem());
            items.push_back({.text = tr("Close"), .onTriggered = [area, id] { area->closePanel(id); }});
        }
        // the home's handler, for a tab of a floating window too
        if (DockArea* handling = area->home() ? area->home() : area; handling->onTabMenu())
            handling->onTabMenu()(id, items);
        showContextMenu(*this, at, std::move(items));
    }

    void onMouse(MouseEvent& event) override {
        DockArea* area = owner_.area();
        switch (event.type) {
        case MouseEventType::Press:
            if (event.button == platform::MouseButton::Right) {
                event.handled = true;
                showTabMenu(event.position);
                return;
            }
            if (event.button != platform::MouseButton::Left)
                return;
            event.handled = true;
            if (closable_ && closeRect().contains(event.position)) {
                pressedClose_ = true;
                return;
            }
            owner_.setActive(index_);
            pressed_ = true;
            pressPoint_ = mapToRoot(event.position);
            invalidatePaint();
            break;
        case MouseEventType::Move: {
            if (const bool over = closable_ && closeRect().contains(event.position); over != closeHovered_) {
                closeHovered_ = over;
                invalidatePaint();
            }
            if (!pressed_ || !area)
                return;
            const Point at = mapToRoot(event.position);
            const Point moved = at - pressPoint_;
            if (std::hypot(moved.x, moved.y) > dragThreshold) {
                // the area goes on with it (it has the mouse now): this tab may go
                pressed_ = false;
                invalidatePaint();
                area->beginDrag(owner_, index_, pressPoint_);
                area->dragTo(at);
            }
            event.handled = true;
            break;
        }
        case MouseEventType::Release:
            if (event.button != platform::MouseButton::Left)
                return;
            event.handled = true;
            if (pressedClose_) {
                pressedClose_ = false;
                if (area && closeRect().contains(event.position))
                    area->closePanel(owner_.panelId(index_));      // after the event: this tab goes with it
                return;
            }
            pressed_ = false;
            invalidatePaint();
            if (area && area->dragging())
                area->endDrag(mapToRoot(event.position), true);     // may take this tab away (after the event)
            break;
        case MouseEventType::Wheel:
            break;
        }
    }

    void onHoverChanged(bool hovered) override {
        if (!hovered)
            closeHovered_ = false;
        invalidatePaint();
    }

private:
    // The × at the end side.
    Rect closeRect() const {
        const float y = size().height / 2 - 8;
        return rightToLeft() ? Rect{6, y, 16, 16} : Rect{size().width - 22, y, 16, 16};
    }

    DockTabs& owner_;
    paint::Painter::Mark dropMark_;
    std::size_t index_;
    bool closable_;
    bool active_;
    Label* label_ = nullptr;
    bool pressed_ = false;
    bool pressedClose_ = false;
    bool closeHovered_ = false;
    Point pressPoint_;
};

// The tabs of a stack side by side, each as wide as it wants. When they do not fit they are scrolled: by the wheel, by
// the bar along its bottom (every scrolling widget's ScrollBar, without a track: shown while the mouse is over the tabs;
// its thumb dragged, or pressed beside it for a page), and so that the tab shown is in view.
class TabRow final : public Widget {
public:
    TabRow() {
        setClipsChildren(true);
        slide_.set(1);
    }

    // The tab at `index` comes into view when it is next arranged.
    void reveal(std::size_t index) {
        reveal_ = index;
        smooth_.stop();
        invalidateLayout();
    }

    void placeActiveTab(std::size_t index) {
        if (index < children().size()) {
            auto& tab = static_cast<DockTab&>(*children()[index]);
            Rect bounds = tab.bounds();
            bounds.y = area_.y + tab.dropOffset();
            tab.arrange(bounds);
        }
    }

protected:
    Size measureContent(Size available) override {
        Size size;
        for (const auto& tab : children()) {
            const Size s = tab->measure({unbounded, available.height});
            size.width += s.width;
            size.height = std::max(size.height, s.height);
        }
        return size;
    }

    void arrangeContent(const Rect& content) override {
        area_ = content;
        std::vector<float> widths;
        total_ = 0;
        for (const auto& tab : children()) {
            widths.push_back(tab->measure({unbounded, content.height}).width);
            total_ += widths.back();
        }
        if (reveal_ && *reveal_ < widths.size()) {
            float start = 0;
            for (std::size_t i = 0; i < *reveal_; ++i)
                start += widths[i];
            const float end = start + widths[*reveal_];
            if (start < offset_)
                offset_ = start;
            else if (end > offset_ + content.width)
                offset_ = end - content.width;
        }
        reveal_.reset();
        offset_ = std::clamp(offset_, 0.0f, maxOffset());
        // where each tab starts, from the bar's start (not scrolled); a tab that was elsewhere (one before it closed, it was
        // moved) slides there from where it showed (the theme's normal motion)
        std::vector<float> starts(widths.size());
        std::vector<std::string> ids(widths.size());
        bool moved = false;
        float sum = 0;
        for (std::size_t i = 0; i < widths.size(); ++i) {
            starts[i] = sum;
            sum += widths[i];
            ids[i] = static_cast<const DockTab&>(*children()[i]).panelId();
            if (const auto it = targets_.find(ids[i]); it != targets_.end() && it->second != starts[i])
                moved = true;
        }
        if (moved) {
            shifts_.assign(widths.size(), 0.0f);
            for (std::size_t i = 0; i < widths.size(); ++i) {
                if (const auto it = shown_.find(ids[i]); it != shown_.end())
                    shifts_[i] = it->second - starts[i];
            }
            const UiContext* ui = context();
            slide_.set(0);
            slide_.animateTo(scheduler(), 1, ui ? Duration(ui->theme.motion.normal) : Duration::zero(), Easing::OutCubic);
        } else if (shifts_.size() != widths.size()) {
            shifts_.assign(widths.size(), 0.0f);
        }
        targets_.clear();
        shown_.clear();
        const float left = 1 - slide_.value();      // of the way still to go
        // from the start side, less what is scrolled
        const bool rtl = rightToLeft();
        for (std::size_t i = 0; i < widths.size(); ++i) {
            const float start = starts[i] + shifts_[i] * left;
            const float at = start - offset_;
            const float x = rtl ? content.right() - at - widths[i] : content.x + at;
            const auto& tab = static_cast<const DockTab&>(*children()[i]);
            children()[i]->arrange({x, content.y + tab.dropOffset(), widths[i], content.height});
            targets_[ids[i]] = starts[i];
            shown_[ids[i]] = start;
        }
    }

    void paintOver(PaintContext& context) override {
        if (maxOffset() <= 0 || !(hovered() || bar_.dragging()))
            return;
        placeBar();
        bar_.paint(context, context.ui.theme.scrollBar, false);
    }

    // its bar along the bottom first: pressed (its thumb, or beside it: a page), its thumb dragged, let go; the mouse over
    // it or not
    void onPreviewMouse(MouseEvent& event) override {
        if (event.type == MouseEventType::Wheel || maxOffset() <= 0)
            return;
        placeBar();
        if (bar_.mouse(event))
            event.handled = true;
    }

    void onMouse(MouseEvent& event) override {
        if (maxOffset() <= 0)
            return;
        if (event.type != MouseEventType::Wheel) {
            // its thumb dragged, let go (what it has, after a press on it, comes here)
            placeBar();
            if (bar_.mouse(event))
                event.handled = true;
            return;
        }
        // up (or left in left to right) towards the start; as every scrolling widget: further as the wheel turns faster
        const float step = (-event.wheelDelta.y + (rightToLeft() ? -event.wheelDelta.x : event.wheelDelta.x)) * wheelStep;
        const WheelScroll w = wheelScroll(smooth_, scheduler(), offset_, step, event.wheelPrecise, maxOffset());
        const UiContext* ui = context();
        if (w.moved) {
            reveal_.reset();        // scrolled by the user: where the user says
            smooth_.scrollTo(scheduler(), offset_, w.target, ui ? Duration(ui->theme.motion.scroll) : Duration::zero(), w.aimed);
        }
        event.handled = w.moved;
    }

    void onHoverChanged(bool hovered) override {
        if (!hovered)
            bar_.leave();
        invalidatePaint();
    }

private:
    float maxOffset() const { return std::max(0.0f, total_ - area_.width); }

    // its bar along the bottom: a strip as high as where a press is on it
    void placeBar() {
        const UiContext* ui = context();
        if (!ui) {
            bar_.hide();
            return;
        }
        bar_.place({area_.x, size().height - thumbZone, area_.width, thumbZone}, total_, area_.width, offset_, smooth_.target(offset_),
                   rightToLeft(), ui->theme.scrollBar.minimumThumb);
    }

    // `offset` shown: the tabs moved there (nothing measured again)
    void show(double offset) {
        offset_ = std::clamp(static_cast<float>(offset), 0.0f, maxOffset());
        rearrange();
        invalidatePaint();
    }

    Rect area_;
    float total_ = 0;
    float offset_ = 0;          // dips scrolled from the start
    std::optional<std::size_t> reveal_;
    SmoothScroll smooth_{[this](double offset) { show(offset); }};
    ScrollBar bar_{Orientation::Horizontal,
                   [this](double offset, bool eased) {
                       reveal_.reset();        // scrolled by the user: where the user says
                       const UiContext* ui = context();
                       if (eased) {
                           smooth_.scrollTo(scheduler(), offset_, offset, ui ? Duration(ui->theme.motion.scroll) : Duration::zero());
                       } else {
                           smooth_.stop();
                           show(offset);
                       }
                   },
                   [this] { invalidatePaint(); }};
    // the tabs sliding to their places: where each starts, and showed, by its panel's id; how far each still is
    std::unordered_map<std::string, float> targets_;
    std::unordered_map<std::string, float> shown_;
    std::vector<float> shifts_;
    Animation slide_{[this] {
        rearrange();
        invalidatePaint();      // (the tabs moved: what the row painted, painted again)
    }};
};

// A button after a stack's tabs: an icon, a background while the mouse is over it; clicked, its handler after the event.
class DockToolButton final : public Widget {
public:
    DockToolButton(std::function<void(PaintContext&, const Rect&, Color)> icon, std::function<void()> onClick)
        : icon_(std::move(icon)), onClick_(std::move(onClick)) {
        setAlignment(Alignment::Start, Alignment::Center);
    }

protected:
    Size measureContent(Size) override { return {24, 24}; }

    void paint(PaintContext& context) override {
        const Palette& palette = context.ui.theme.palette;
        const Rect r{0, 0, size().width, size().height};
        if (hovered())
            context.painter.fillRoundedRect(r, context.ui.theme.dock.cornerRadius, pressed_ ? palette.pressed : palette.hover);
        const DockStyle& s = context.ui.theme.dock;
        if (icon_)
            icon_(context, {r.center().x - 6, r.center().y - 6, 12, 12}, hovered() ? s.text : s.mutedText);
    }

    void onMouse(MouseEvent& event) override {
        if (event.button != platform::MouseButton::Left || event.type == MouseEventType::Move || event.type == MouseEventType::Wheel)
            return;
        event.handled = true;
        if (event.type == MouseEventType::Press) {
            pressed_ = true;
        } else if (std::exchange(pressed_, false) && Rect{0, 0, size().width, size().height}.contains(event.position) && onClick_) {
            // it may take this button away (another panel shown, this one floated): after the event
            if (UiRoot* r = root())
                r->defer(onClick_);
            else
                onClick_();
        }
        invalidatePaint();
    }

    void onHoverChanged(bool) override { invalidatePaint(); }

private:
    std::function<void(PaintContext&, const Rect&, Color)> icon_;
    std::function<void()> onClick_;
    bool pressed_ = false;
};

// The float button's icons: a box with an arrow out of its corner (float), a box filled at its bottom (dock).
void floatIcon(PaintContext& context, const Rect& r, Color color) {
    paint::Painter& p = context.painter;
    p.strokeRoundedRect({r.x + 0.5f, r.y + 3.5f, r.width - 4, r.height - 4}, 1.5f, 1.2f, color);
    p.drawLine({r.x + r.width * 0.45f, r.y + r.height * 0.55f}, {r.right(), r.y}, 1.2f, color);
    p.drawLine({r.right() - 5, r.y}, {r.right(), r.y}, 1.2f, color);
    p.drawLine({r.right(), r.y}, {r.right(), r.y + 5}, 1.2f, color);
}

void dockIcon(PaintContext& context, const Rect& r, Color color) {
    paint::Painter& p = context.painter;
    p.strokeRoundedRect({r.x + 0.5f, r.y + 0.5f, r.width - 1, r.height - 1}, 1.5f, 1.2f, color);
    p.fillRect({r.x + 0.5f, r.y + r.height * 0.55f, r.width - 1, r.height * 0.45f - 0.5f}, color);
}

// ---- layouts as JSON ----

void appendNumber(std::string& out, float value) {
    char text[32];
    std::snprintf(text, sizeof text, "%g", static_cast<double>(value));
    out += text;
}

void writeNode(std::string& out, const Widget& node, const Widget* center) {
    out += "{\"share\":";
    appendNumber(out, node.stretch() > 0 ? node.stretch() : 1.0f);
    if (&node == center) {
        out += ",\"center\":true";
        if (const auto* tabs = dynamic_cast<const DockTabs*>(&node)) {
            // a stack: its panels too
            out += ",\"tabs\":[";
            for (std::size_t i = 0; i < tabs->count(); ++i) {
                if (i > 0)
                    out += ',';
                json::appendString(out, tabs->panelId(i));
            }
            out += "],\"active\":";
            appendNumber(out, static_cast<float>(tabs->active()));
        }
        out += '}';
    } else if (const auto* split = dynamic_cast<const DockSplit*>(&node)) {
        out += split->orientation() == Orientation::Horizontal ? ",\"split\":\"horizontal\",\"panes\":[" : ",\"split\":\"vertical\",\"panes\":[";
        bool first = true;
        for (const auto& child : split->children()) {
            if (!first)
                out += ',';
            writeNode(out, *child, center);
            first = false;
        }
        out += "]}";
    } else if (const auto* tabs = dynamic_cast<const DockTabs*>(&node)) {
        out += ",\"tabs\":[";
        for (std::size_t i = 0; i < tabs->count(); ++i) {
            if (i > 0)
                out += ',';
            json::appendString(out, tabs->panelId(i));
        }
        out += "],\"active\":";
        appendNumber(out, static_cast<float>(tabs->active()));
        if (tabs->tabBarHidden())
            out += ",\"hidden\":true";
        out += '}';
    }
}

// The shape of a saved node, before anything is changed for it.
bool validNode(const json::Value& node, std::string& error) {
    if (!node.object()) {
        error = "a node is an object";
        return false;
    }
    if (const json::Value* split = node.member("split")) {
        const json::Value* panes = node.member("panes");
        if (!split->string() || (*split->string() != "horizontal" && *split->string() != "vertical") || !panes || !panes->array()) {
            error = "a split is \"horizontal\" or \"vertical\", with its \"panes\"";
            return false;
        }
        return std::all_of(panes->array()->begin(), panes->array()->end(), [&](const json::Value& pane) { return validNode(pane, error); });
    }
    if (node.member("center"))
        return true;
    const json::Value* tabs = node.member("tabs");
    if (!tabs || !tabs->array() ||
        !std::all_of(tabs->array()->begin(), tabs->array()->end(), [](const json::Value& id) { return id.string() != nullptr; })) {
        error = "a node is a split or has its \"tabs\" (panel ids)";
        return false;
    }
    return true;
}

float numberOf(const json::Value* value, float otherwise) {
    const double* number = value ? std::get_if<double>(&value->data) : nullptr;
    return number ? static_cast<float>(*number) : otherwise;
}

// The node `saved` describes, with the panels it names taken from `panels` (and the center, where it says); none when it
// would be empty.
std::unique_ptr<Widget> buildNode(const json::Value& saved, std::map<std::string, DockPanel>& panels, std::unique_ptr<Widget>& center,
                                  bool barsHide) {
    const float share = std::max(0.01f, numberOf(saved.member("share"), 1));
    if (saved.member("center")) {
        if (center) {
            center->setStretch(share);
            // a center stack: the panels it names back in it
            const json::Value* tabs = saved.member("tabs");
            if (auto* stack = dynamic_cast<DockTabs*>(center.get()); stack && tabs && tabs->array()) {
                for (const json::Value& id : *tabs->array()) {
                    const auto panel = id.string() ? panels.find(*id.string()) : panels.end();
                    if (panel == panels.end())
                        continue;
                    stack->add(std::move(panel->second));
                    panels.erase(panel);
                }
                if (stack->count() > 0)
                    stack->setActive(std::min(static_cast<std::size_t>(std::max(0.0f, numberOf(saved.member("active"), 0))), stack->count() - 1));
            }
        }
        return std::move(center);
    }
    if (const json::Value* split = saved.member("split")) {
        auto node = std::make_unique<DockSplit>(*split->string() == "horizontal" ? Orientation::Horizontal : Orientation::Vertical);
        for (const json::Value& pane : *saved.member("panes")->array()) {
            if (auto child = buildNode(pane, panels, center, barsHide))
                node->addChild(std::move(child));
        }
        if (node->children().empty())
            return nullptr;
        if (node->children().size() == 1) {     // a split of one is that one
            std::unique_ptr<Widget> only = node->removeChild(*node->children().front());
            only->setStretch(share);
            return only;
        }
        node->setStretch(share);
        return node;
    }
    auto tabs = std::make_unique<DockTabs>();
    std::vector<DockPanel> toolbarPanels;
    for (const json::Value& id : *saved.member("tabs")->array()) {
        const auto panel = panels.find(*id.string());
        if (panel == panels.end())
            continue;
        auto* toolbar = dynamic_cast<ToolBar*>(panel->second.content.get());
        if (toolbar && toolbar->wrapping()) toolbarPanels.push_back(std::move(panel->second));
        else tabs->add(std::move(panel->second));
        panels.erase(panel);
    }
    if (!toolbarPanels.empty()) {
        if (toolbarPanels.size() == 1 && tabs->count() == 0) tabs->add(std::move(toolbarPanels.front()));
        else {
            auto split = std::make_unique<DockSplit>(Orientation::Vertical);
            for (auto& panel : toolbarPanels) {
                auto isolated = std::make_unique<DockTabs>();
                isolated->add(std::move(panel));
                isolated->setTabBarHidden(barsHide);
                isolated->setStretch(0.05f);
                split->addChild(std::move(isolated));
            }
            if (tabs->count()) { tabs->setStretch(1); split->addChild(std::move(tabs)); }
            split->setStretch(share);
            return split;
        }
    }
    if (tabs->count() == 0)
        return nullptr;
    tabs->setActive(std::min(static_cast<std::size_t>(std::max(0.0f, numberOf(saved.member("active"), 0))), tabs->count() - 1));
    const json::Value* hidden = saved.member("hidden");
    const bool* yes = hidden ? std::get_if<bool>(&hidden->data) : nullptr;
    tabs->setTabBarHidden(yes && *yes && barsHide);
    tabs->setStretch(share);
    return tabs;
}

// The stacks of a tree: in its splits, not in its center (whose areas are others).
template <class F>
void forEachTabs(Widget& node, F&& f) {
    if (auto* tabs = dynamic_cast<DockTabs*>(&node)) {
        f(*tabs);
        return;
    }
    if (dynamic_cast<DockSplit*>(&node)) {
        for (const auto& child : node.children())
            forEachTabs(*child, f);
    }
}

// The guide for `side` in `content`, a cross of five in its middle, as large as it lets them be (12 to 32 dips).
Rect guideIn(const Rect& content, bool rtl, DockSide side) {
    constexpr float gap = 4;
    const float g = std::clamp((std::min(content.width, content.height) - 2 * gap - 8) / 3, 12.0f, 32.0f);
    const Point c = content.center();
    float dx = 0, dy = 0;
    switch (side) {
    case DockSide::Center: break;
    case DockSide::Start: dx = rtl ? 1.0f : -1.0f; break;
    case DockSide::End: dx = rtl ? -1.0f : 1.0f; break;
    case DockSide::Top: dy = -1; break;
    case DockSide::Bottom: dy = 1; break;
    }
    return {c.x - g / 2 + dx * (g + gap), c.y - g / 2 + dy * (g + gap), g, g};
}

// The guide at the middle of an area's edge (its coordinates), to dock along that edge of all of it; and where what is
// dropped there goes.
Rect edgeGuide(Size area, bool rtl, DockSide side) {
    constexpr float g = 28, margin = 10;
    const bool left = (side == DockSide::Start) != rtl;
    switch (side) {
    case DockSide::Start:
    case DockSide::End: return {left ? margin : area.width - margin - g, area.height / 2 - g / 2, g, g};
    case DockSide::Top: return {area.width / 2 - g / 2, margin, g, g};
    case DockSide::Bottom: return {area.width / 2 - g / 2, area.height - margin - g, g, g};
    case DockSide::Center: break;
    }
    return {};
}

bool splitsHorizontally(DockSide side) {
    return side == DockSide::Start || side == DockSide::End;
}

float along(Size size, bool horizontal) {
    return horizontal ? size.width : size.height;
}

// Where a dropped tab goes in a stack (below its tabs) or a center (all of it), in its coordinates.
Rect dropRoom(const Widget& node) {
    const auto* tabs = dynamic_cast<const DockTabs*>(&node);
    const float bar = tabs ? tabs->barHeight() : 0.0f;
    return {0, bar, node.size().width, std::max(0.0f, node.size().height - bar)};
}

Rect guideOf(const Widget& node, DockSide side) {
    return guideIn(dropRoom(node), node.rightToLeft(), side);
}

void collectPanels(const json::Value& node, std::vector<std::string>& ids) {
    if (const json::Value* tabs = node.member("tabs"); tabs && tabs->array()) {
        for (const json::Value& id : *tabs->array()) {
            if (id.string())
                ids.push_back(*id.string());
        }
    }
    if (const json::Value* panes = node.member("panes"); panes && panes->array()) {
        for (const json::Value& pane : *panes->array())
            collectPanels(pane, ids);
    }
}

std::size_t indexIn(const Widget& parent, const Widget& child) {
    const auto& children = parent.children();
    return static_cast<std::size_t>(
        std::find_if(children.begin(), children.end(), [&](const auto& c) { return c.get() == &child; }) - children.begin());
}

} // namespace

// ---- stacks ----

SizePolicy DockTabs::horizontalSizePolicy() const {
    const auto own = Widget::horizontalSizePolicy();
    return own != SizePolicy::Automatic || entries_.empty() ? own : entries_[active_].content->horizontalSizePolicy();
}
SizePolicy DockTabs::verticalSizePolicy() const {
    const auto own = Widget::verticalSizePolicy();
    return own != SizePolicy::Automatic || entries_.empty() ? own : entries_[active_].content->verticalSizePolicy();
}
Size DockTabs::sizeHint() const {
    if (!toolbarOnly()) return Widget::sizeHint();
    const auto* content = entries_[active_].content;
    const auto hint = content->sizeHint();
    const auto margin = content->margin();
    return {hint.width + margin.horizontal() + 2, hint.height + margin.vertical() + barHeight() + 1};
}

bool DockTabs::toolbarOnly() const {
    return !entries_.empty() && std::all_of(entries_.begin(), entries_.end(), [](const auto& entry) {
        auto* toolbar = dynamic_cast<ToolBar*>(entry.content);
        return toolbar && toolbar->wrapping();
    });
}

bool DockTabs::compactToolbarHeader() const {
    return toolbarOnly() && static_cast<ToolBar*>(entries_[active_].content)->dockedVertically();
}

Size DockTabs::leastSize() const {
    Size least = toolbarOnly() ? Size{36, 36} : minimumSize();
    for (const Entry& e : entries_) {
        if (!e.content)
            continue;
        // the panel under the bar, inside the stack's edge (a dip at its sides and bottom)
        const Size panel = e.content->minimumLayoutSize();
        const Insets m = e.content->margin();
        least.width = std::max(least.width, panel.width + m.horizontal() + 2);
        least.height = std::max(least.height, panel.height + m.vertical() + barHeight() + 1);
    }
    if (toolbarOnly() && title_) least.width = std::max(least.width, reserve_ + 80);
    return least;
}

Size DockTabs::greatestSize(Size available) const {
    // A stack containing ordinary panels keeps its normal freedom to resize.
    if (entries_.empty()) return maximumSize();
    Size limit{0, 0};
    for (const auto& entry : entries_) {
        auto* toolbar = dynamic_cast<ToolBar*>(entry.content);
        if (!toolbar || !toolbar->wrapping()) return maximumSize();
        const auto margin = toolbar->margin();
        const auto size = toolbar->greatestSize({std::max(0.0f, available.width - margin.horizontal() - 2), std::max(0.0f, available.height - margin.vertical() - barHeight() - 1)});
        limit.width = std::max(limit.width, size.width + margin.horizontal() + 2);
        limit.height = std::max(limit.height, size.height + margin.vertical() + barHeight() + 1);
    }
    return {std::min(limit.width, maximumSize().width), std::min(limit.height, maximumSize().height)};
}

DockTabs::DockTabs() {
    setMinimumSize({90, 70});
    setClipsChildren(true);
    bar_ = &addChild(std::make_unique<TabRow>());
    auto tools = std::make_unique<Widget>();
    tools->setLayout(std::make_unique<StackLayout>(Orientation::Horizontal));
    tools->setHitTestVisible(false);        // between the buttons: the stack
    tools->setPadding({2, 0, 4, 0});
    tools_ = &addChild(std::move(tools));
    barShown_.set(1);
}

static DockArea* enclosingArea(const Widget& widget) {
    for (Widget* w = widget.parent(); w; w = w->parent()) {
        if (auto* area = dynamic_cast<DockArea*>(w))
            return area;
    }
    return nullptr;
}

DockArea* DockTabs::area() const {
    return enclosingArea(*this);
}

const DockStyle& DockTabs::style() const {
    if (const UiContext* ui = context())
        return ui->theme.dock;
    static const DockStyle unstyled = Theme::dark().dock;
    return unstyled;
}

std::optional<std::size_t> DockTabs::indexOf(std::string_view id) const {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].id == id)
            return i;
    }
    return std::nullopt;
}

void DockTabs::add(DockPanel panel, std::size_t index) {
    const auto* toolbar = dynamic_cast<ToolBar*>(panel.content.get());
    if (!entries_.empty() && (toolbarOnly() || (toolbar && toolbar->wrapping())))
        if (auto* dock = area()) {
            dock->addPanel(std::move(panel), this, DockSide::Bottom);
            return;
        }
    index = std::min(index, entries_.size());
    std::unique_ptr<Widget> content = panel.content ? std::move(panel.content) : std::make_unique<Widget>();
    Widget& shown = addChild(std::move(content));
    entries_.insert(entries_.begin() + static_cast<std::ptrdiff_t>(index),
                    Entry{std::move(panel.id), std::move(panel.title), &shown, panel.closable, std::move(panel.buttons), panel.scope, panel.animatePageChange});
    if (entries_.size() > 1)
        setTabBarHidden(false);     // its tabs: to choose between them
    rebuildBar();
    setActive(index);
    if (toolbarOnly() && !(area() && area()->floating())) setTabBarHidden(true);
}

DockPanel DockTabs::take(std::size_t index) {
    if (arrivalTarget_ == entries_[index].content || arrivalTarget_ == this)
        finishArrival();
    if (previousPage_ == entries_[index].content)
        previousPage_ = nullptr;
    Entry entry = std::move(entries_[index]);
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));
    std::unique_ptr<Widget> content = removeChild(*entry.content);
    content->setVisible(true);
    if (index < active_ || active_ >= entries_.size())
        active_ = active_ > 0 ? active_ - 1 : 0;
    rebuildBar();
    if (!entries_.empty())
        setActive(active_);
    else
        rebuildTools();
    return DockPanel{std::move(entry.id), std::move(entry.title), std::move(content), entry.closable, std::move(entry.buttons), entry.scope, entry.animatePageChange};
}

void DockTabs::moveTab(std::size_t from, std::size_t to) {
    if (from >= entries_.size() || to >= entries_.size() || from == to)
        return;
    Entry entry = std::move(entries_[from]);
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(from));
    entries_.insert(entries_.begin() + static_cast<std::ptrdiff_t>(to), std::move(entry));
    rebuildBar();
    setActive(to);
}

void DockTabs::setActive(std::size_t index) {
    finishPageDrop();
    if (entries_.empty())
        return;
    const auto next = std::min(index, entries_.size() - 1);
    if (arrivalTarget_ && (arrivalTarget_ == this ? next != active_ : arrivalTarget_ != entries_[next].content))
        finishArrival();
    if (next != active_ && paintedTab_) {
        const auto* ui = context();
        if (ui && ui->theme.reliefBricks && style().tabsJoined) {
            selectionFrom_ = *paintedTab_;
            selectionMove_.set(0);
            selectionMove_.animateTo(scheduler(), 1, std::chrono::milliseconds(100), Easing::OutCubic);
        }
    }
    active_ = next;
    if (!entries_[next].animatePageChange)
        blendPages_ = false;
    for (std::size_t i = 0; i < entries_.size(); ++i)
        entries_[i].content->setVisible(i == active_);
    // the tabs are told in place: one of them may be the one pressed, in its own handler
    for (std::size_t i = 0; i < bar_->children().size(); ++i)
        static_cast<DockTab&>(*bar_->children()[i]).setActive(i == active_);
    static_cast<TabRow&>(*bar_).reveal(active_);
    rebuildTools();
    invalidateLayout();
    // the area's handler (its home's, for a floating window's stack)
    if (DockArea* a = area()) {
        DockArea* handling = a->group_->home ? a->group_->home : a;
        if (handling->onPanelShown_)
            handling->onPanelShown_(*this, entries_[active_].id);
    }
}

void DockTabs::playPageDrop() {
    if (entries_.empty() || !visibleInTree() || !scheduler() || !scheduler()->animationsEnabled())
        return;
    selectionMove_.set(1);
    pageDrop_.set(-pageDropHeight);
    pageDrop_.animateTo(scheduler(), 0, std::chrono::milliseconds(160), Easing::InOutCubic);
    placePageDrop();
}

void DockTabs::placePageDrop() {
    rearrange();
    static_cast<TabRow&>(*bar_).placeActiveTab(active_);
    invalidatePaint();
}

void DockTabs::finishPageDrop() {
    if (pageDrop_.running()) {
        pageDrop_.set(0);
        placePageDrop();
    }
}

void DockTabs::land(std::optional<Rect> from, bool wholeStack, PreviousLayout previous) {
    previous_ = std::move(previous);
    arrive(wholeStack ? *this : *entries_[active_].content, false, from);
}

void DockTabs::rise() {
    previous_ = {};
    arrive(*this, true);
}

void DockTabs::finishArrival() {
    landing_.set(1);
    arrivalTarget_ = nullptr;
    motion_ = {};
    previous_ = {};
}

float DockTabs::LandingTimeline::Layer::at(float progress) const {
    return glw::motion::phase(progress, begin, end);
}

DockTabs::LandingTimeline DockTabs::LandingTimeline::compose(Duration duration, Duration chart) {
    // The stack leads. The tab follows close enough for the page to overlap its landing.
    const Duration stackEnd = duration * 2 / 3;
    const Duration tabStart = stackEnd * 43 / 100;
    const Duration contentStart = stackEnd * 55 / 100;
    const Duration total = std::max(duration, contentStart + chart * 3 / 4);
    const auto fraction = [total](Duration part) { return durationFraction(part, total); };
    return {.stack = {0, fraction(stackEnd)},
            .tab = {fraction(tabStart), fraction(duration * 7 / 10)},
            .content = {fraction(contentStart), 1},
            .opacity = {0, fraction(duration / 2)},
            .total = total,
            .contentDelay = contentStart};
}

void DockTabs::arrive(const Widget& target, bool fromBehind, std::optional<Rect> from) {
    const UiContext* ui = context();
    if (!ui || !ui->scheduler || !ui->scheduler->animationsEnabled() || entries_.empty()) {
        finishArrival();
        return;
    }
    const auto& style = ui->theme.dock;
    const Duration base = fromBehind ? style.rising : style.landing;
    if (base <= Duration::zero()) {
        finishArrival();
        return;
    }

    Widget& page = *entries_[active_].content;
    std::vector<Chart*> charts;
    Duration chartDuration{};
    const auto collect = [&](auto& visit, Widget& widget) -> void {
        if (!widget.visible()) return;
        if (auto* chart = dynamic_cast<Chart*>(&widget)) {
            const Duration replay = chart->entranceDuration();
            if (replay > Duration::zero()) {
                charts.push_back(chart);
                chartDuration = std::max(chartDuration, replay);
            }
        }
        for (const auto& child : widget.children()) visit(visit, *child);
    };
    if (page.visibleInTree()) collect(collect, page);

    const bool localLanding = !fromBehind && ui->docking && !ui->docking->placesWindows();
    const DockArea* owner = area();
    motion_ = dockMotion(ui->theme, fromBehind, from, toolbarOnly(), localLanding,
                         owner ? owner->group_->landing : std::nullopt, owner ? owner->group_->rising : std::nullopt);
    motion_.localDrop = previous_.localDrop;
    Duration duration = std::max(base, chartDuration);
    Duration delay{};
    if (!fromBehind) {
        selectionMove_.set(1);
        timeline_ = LandingTimeline::compose(base, chartDuration);
        duration = timeline_.total;
        delay = timeline_.contentDelay;
        motion_.stages = Arrival::LandingStages{.page = &page, .sourceWindow = previous_.window};
        if (previous_.window) motion_.controls = &previous_.controls;
    } else if (!charts.empty()) {
        motion_.carryCharts = true;
    }

    static std::atomic<std::uint64_t> nextSequence{0};
    motion_.sequence = nextSequence.fetch_add(1, std::memory_order_relaxed) + 1;
    arrivalTarget_ = &target;
    landing_.set(0);
    landing_.animateTo(ui->scheduler, 1, duration, Easing::Linear);
    invalidatePaint();
    const auto direction = fromBehind ? Chart::EntranceDirection::Rising : Chart::EntranceDirection::Landing;
    for (auto* chart : charts) chart->playEntrance(duration - delay, delay, direction);
}

std::optional<Arrival> DockTabs::arrival() const {
    return arrivalFor(*this);
}

std::optional<Arrival> DockTabs::childArrival(const Widget& child) const {
    return arrivalFor(child);
}

bool DockTabs::paintsHiddenChild(const Widget& child) const {
    return blendPages_ && previousCell_ && previousPage_ == &child && !entries_.empty() && entries_[active_].content != &child &&
           (!motion_.stages || landing_.value() < timeline_.content.begin);
}

std::optional<paint::Lifted> DockTabs::childLifted(const Widget& child) const {
    if (!blendPages_ || !previousCell_ || entries_.empty() || previousPage_ == entries_[active_].content)
        return std::nullopt;
    const bool outgoing = previousPage_ == &child;
    if (!outgoing && (&child != entries_[active_].content || arrivalFor(child)))
        return std::nullopt;
    const DockArea* owner = area();
    if (!owner || !owner->reflow_.running())
        return std::nullopt;
    // Clear the old page before the new content starts. Its text should not
    // show through a chart while the chart and its controls are settling.
    const float t = outgoing && motion_.stages
        ? ease(Easing::InOutCubic, glw::motion::phase(landing_.value(), 0, timeline_.content.begin))
        : owner->reflow_.value();
    if (!context()->theme.reliefBricks)
        return paint::Lifted{.alpha = outgoing ? 1 - t : t};

    // The page underneath remains legible as the foreground passes over it.
    // When uncovered, it comes forward the last few dips from that same depth.
    const float depth = outgoing ? t : 1 - t;
    const float opacity = outgoing ? 1 - t * t : 0.55f + 0.45f * t;
    return paint::Lifted{.lift = -14 * depth, .shift = {0, 3 * depth}, .alpha = opacity};
}

std::optional<Arrival> DockTabs::tabArrival(std::size_t index) const {
    if (index != active_ || index >= entries_.size() || index >= bar_->children().size())
        return std::nullopt;
    auto motion = arrivalTarget_ == this ? arrivalFor(*this) : arrivalFor(*entries_[index].content);
    if (!motion || !motion->stages || !motion->stages->tab)
        return std::nullopt;
    motion->from = previous_.tab;
    if (!usesLocalLanding(motion->landing)) {
        if (motion->landing != LandingMotion::Cascade)
            motion->landing = LandingMotion::Glide;
        if (!motion->from) {
            const Widget& tab = *bar_->children()[index];
            const Size size = tab.size();
            Rect local = tab.transformToRoot().map(Rect{0, 0, size.width, size.height});
            local.y -= 12;
            motion->from = local;
        }
    }
    motion->controls = nullptr;
    motion->individualControls = false;
    motion->dockTab = true;
    motion->progress = motion->stages->tabProgress;
    motion->opacity *= ease(Easing::OutCubic, glw::motion::phase(motion->progress, 0, 0.20f));
    motion->stages.reset();
    return motion;
}

std::optional<Arrival> DockTabs::arrivalFor(const Widget& target) const {
    if (arrivalTarget_ != &target || !landing_.running())
        return std::nullopt;
    Arrival motion = motion_;
    motion.progress = landing_.value();
    if (motion.stages) {
        motion.stages->frameProgress = timeline_.stack.at(motion.progress);
        motion.stages->tabProgress = timeline_.tab.at(motion.progress);
        motion.stages->pageProgress = timeline_.content.at(motion.progress);
        const float fade = timeline_.opacity.at(motion.progress);
        motion.opacity = std::lerp(0.22f, 1.0f, fade * fade * (3 - 2 * fade));
        if (bar_->visible() && active_ < bar_->children().size() &&
            (motion.stages->tabProgress < 1 || motion.opacity < 1))
            motion.stages->tab = bar_->children()[active_].get();
    }
    return motion;
}

void DockTabs::rebuildTools() {
    while (!tools_->children().empty())
        tools_->removeChild(*tools_->children().back());
    if (entries_.empty())
        return;
    for (const DockButton& button : entries_[active_].buttons)
        tools_->add(std::make_unique<DockToolButton>(button.icon, button.onClick));
    // the float button, where there are windows to float in (not on a stack whose documents stay in it)
    const UiContext* ui = context();
    if (!ui || !ui->docking || entries_.size() <= 1)
        return;
    if (const DockArea* a = area(); a && a->centerFixed() && a->centerStack() == this)
        return;
    auto icon = [this](PaintContext& context, const Rect& r, Color color) {
        const DockArea* a = area();
        (a && a->floating() ? dockIcon : floatIcon)(context, r, color);
    };
    tools_->add(std::make_unique<DockToolButton>(icon, [this] {
        if (DockArea* a = area(); a && !entries_.empty())
            a->toggleFloating(entries_[active_].id);
    }));
}

void DockTabs::onRootChanged() {
    finishPageDrop();
    rebuildTools();     // the float button: with a docking host only
}

void DockTabs::onVisibleChanged(bool visible) {
    if (!visible)
        finishPageDrop();
}

void DockTabs::renamePanel(std::size_t index, std::string id, LocalizedText title) {
    if (index >= entries_.size())
        return;
    entries_[index].id = std::move(id);
    entries_[index].title = std::move(title);
    rebuildBar();
    invalidateLayout();
}

void DockTabs::rebuildBar() {
    paintedTab_.reset();
    selectionMove_.set(1);
    while (!bar_->children().empty())
        bar_->removeChild(*bar_->children().back());
    for (std::size_t i = 0; i < entries_.size(); ++i)
        bar_->add(std::make_unique<DockTab>(*this, i, entries_[i].title, entries_[i].closable, i == active_));
}

Size DockTabs::measureContent(Size available) {
    tools_->setPadding(compactToolbarHeader() ? Insets{} : Insets{2, 0, 4, 0});
    const float bar = barHeight();
    bar_->measure({available.width, style().tabHeight});
    tools_->measure({unbounded, style().tabHeight});
    Size content;
    for (const Entry& e : entries_) {
        if (e.content->visible())
            content = e.content->measure({available.width, std::max(0.0f, available.height - bar)});
    }
    return {content.width, bar + content.height};
}

void DockTabs::arrangeContent(const Rect& content) {
    const float bar = barHeight();
    const float full = style().tabHeight;
    const bool rtl = rightToLeft();
    // the bar: what the window buttons leave (a floating window's), the tools at its end, the tabs before them; going or
    // coming back, it slides up out of the stack (cut by it)
    const float reserve = std::min(reserve_, content.width);
    const Rect line{reserveLeft_ ? content.x + reserve : content.x, content.y - (full - bar), content.width - reserve, full};
    const float tools = std::min(tools_->measure({unbounded, full}).width, compactToolbarHeader() ? std::max(0.0f, line.width - 12) : line.width);
    arrangeInCell(*tools_, {rtl ? line.x : line.right() - tools, line.y, tools, full}, rtl);
    // a window's title keeps a little room after its tabs, to drag the window by
    const float grip = title_ ? std::min(titleGrip, line.width - tools) : 0.0f;
    // a raised stack's tabs: the first after its rounded corner (a folder's tab off it), not over it
    const DockStyle& s = style();
    const float lead = compactToolbarHeader() ? 0.0f : tabs::leadingInset(s, line.width);
    const float tabs = std::max(0.0f, line.width - tools - grip - lead);
    arrangeInCell(*bar_, {rtl ? line.right() - lead - tabs : line.x + lead, line.y, tabs, full}, rtl);
    // the panel inside the stack's edge (drawn under it: what reaches its side or bottom would cover it)
    constexpr float edge = 1;
    const Rect below{content.x + edge, content.y + bar + pageDropOffset(), std::max(0.0f, content.width - 2 * edge), std::max(0.0f, content.height - bar - edge)};
    for (const Entry& e : entries_) {
        if (e.content->visible())
            arrangeInCell(*e.content, below, rtl);
    }
}

void DockTabs::setTitleArea(bool title, float reserve, bool left) {
    // where the system places windows, it moves them too: there, the title is its caption
    const UiContext* ui = context();
    auto caption = platform::HitArea::Client;
    if (title && ui && ui->docking && !ui->docking->placesWindows())
        caption = ui->docking->supportsSystemDrag() ? platform::HitArea::DockCaption : platform::HitArea::Caption;
    bar_->setWindowArea(caption);
    setWindowArea(caption);
    if (reserve == reserve_ && left == reserveLeft_ && title == title_)
        return;
    title_ = title;     // its area drags the window from there itself: docking as it goes
    reserve_ = reserve;
    reserveLeft_ = left;
    rearrange();            // in its area's arrangement: the bar again, nothing measured again
}

Rect DockTabs::guide(DockSide side) const {
    return guideIn(dropRoom(*this), rightToLeft(), side);
}

void DockTabs::paint(PaintContext& context) {
    const float bar = barHeight();
    std::optional<Rect> activeTab;
    if (active_ < bar_->children().size()) {
        const Widget& tab = *bar_->children()[active_];
        const Point at = mapFromRoot(tab.mapToRoot({}));
        activeTab = Rect{at.x, at.y - pageDropOffset(), tab.size().width, tab.size().height};
    }
    if (activeTab && selectionMove_.running()) {
        const float t = selectionMove_.value();
        activeTab->x = std::lerp(selectionFrom_.x, activeTab->x, t);
        activeTab->width = std::lerp(selectionFrom_.width, activeTab->width, t);
    }
    paintedTab_ = activeTab;
    if (tabArrival(active_)) activeTab.reset();
    const Point rowAt = mapFromRoot(bar_->mapToRoot({}));
    const Rect row{rowAt.x, rowAt.y, bar_->size().width, bar_->size().height};
    if (pageDrop_.running())
        context.painter.pushTransform({1, {0, pageDropOffset()}});
    tabs::paintStack(context, tabs::surfaceStyle(*this, style()), size(), bar, activeTab, row, tabDropDepth(context.ui.theme, pageDropOffset()));
    if (pageDrop_.running())
        context.painter.popTransform();
}

float DockTabs::barHeight() const {
    return style().tabHeight * barShown_.value();
}

void DockTabs::setTabBarHidden(bool hidden) {
    const DockArea* a = area();
    hidden = hidden && entries_.size() == 1 && !(a && a->floating());
    if (hidden == barHidden_)
        return;
    if (entries_.size() == 1 && size().height > 0)
        if (auto* toolbar = dynamic_cast<ToolBar*>(entries_[0].content); toolbar && toolbar->wrapping())
            toolbarHeight_ = size().height - barHeight();
    barHidden_ = hidden;
    cornerHovered_ = false;
    cornerGrown_.set(0);
    // eased away or back (the theme's motion), its tabs shown meanwhile
    bar_->setVisible(true);
    tools_->setVisible(true);
    const UiContext* ui = context();
    barShown_.animateTo(scheduler(), hidden ? 0.0f : 1.0f, ui ? Duration(ui->theme.motion.normal) : Duration::zero(), Easing::InOutCubic);
    barStepped();
}

void DockTabs::barStepped() {
    if (toolbarHeight_) {
        const float delta = *toolbarHeight_ + barHeight() - size().height;
        Widget* pane = this;
        while (auto* split = dynamic_cast<Splitter*>(pane->parent())) {
            if (split->orientation() == Orientation::Vertical) {
                split->resizePane(*pane, pane->size().height + delta);
                break;
            }
            pane = split;
        }
        if (!barShown_.running()) toolbarHeight_.reset();
    }
    if (barHidden_ && !barShown_.running() && barShown_.value() <= 0) {
        bar_->setVisible(false);    // gone: out of the way of the mouse and the focus
        tools_->setVisible(false);
    }
    invalidateLayout();
    invalidatePaint();
}

bool DockTabs::barGone() const {
    return barHidden_ && !barShown_.running();
}

Rect DockTabs::revealCorner() const {
    // the tongue's room at the start of the top edge, with some around it for the mouse
    constexpr float width = 40, height = 14;
    return rightToLeft() ? Rect{this->size().width - width, 0, width, height} : Rect{0, 0, width, height};
}

void DockTabs::paintOver(PaintContext& context) {
    if (resizing_ && previousCell_ && context.ui.theme.reliefBricks) {
        // A soft contact shadow just inside each travelling edge, underneath the arriving panel.
        const DockArea* owner = area();
        if (owner && owner->reflow_.running()) {
            const Point old = mapFromRoot(owner->mapToRoot({previousCell_->x, previousCell_->y}));
            const Rect before = margin().deflate({old.x, old.y, previousCell_->width, previousCell_->height},
                                                 parent()->rightToLeft());
            const float t = owner->reflow_.value();
            const float strength = 4 * t * (1 - t);
            const float w = size().width, h = size().height;
            constexpr float reach = 16;
            auto& painter = context.painter;
            painter.pushClip({1, barHeight(), std::max(0.0f, w - 2), std::max(0.0f, h - barHeight() - 1)});
            const auto shade = [&](float travelled, Rect outside) {
                const float alpha = strength * std::min(std::abs(travelled) / 40.0f, 1.0f);
                if (alpha > 0.01f)
                    painter.drawShadow(outside, 0, reach, Color{0, 0, 0, 0.30f * alpha});
            };
            shade(before.left(), {-reach, 0, reach, h});
            shade(before.right() - w, {w, 0, reach, h});
            shade(before.top(), {0, barHeight() - reach, w, reach});
            shade(before.bottom() - h, {0, h, w, reach});
            painter.popClip();
        }
    }
    // the tongue: as much of it as the bar is gone, longer under the mouse (eased), a tab's shape and bevel
    const float shown = barHidden_ ? 1 - barShown_.value() : 0.0f;
    if (shown <= 0.01f)
        return;
    const DockStyle& s = style();
    paint::Painter& p = context.painter;
    const bool rtl = rightToLeft();
    const float grown = cornerGrown_.value();
    const float width = 26 + 6 * grown, height = (6 + 5 * grown) * shown;
    const float x = rtl ? size().width - 8 - width : 8.0f;
    const float radius = std::min(std::max(s.tabRadius, 3.0f), (height + 6) / 2);
    // hanging from the top edge: its upper corners above it, cut
    p.pushClip({0, 0, size().width, size().height});
    const Rect tongue{x, -6, width, height + 6};
    const Color color = grown > 0 ? mix(s.selectedTab, s.activeLine, 0.35f * grown) : s.selectedTab;
    paintRaised(p, tongue, radius, withAlpha(color, color.a * shown), withAlpha(s.selectedTabBorder, s.selectedTabBorder.a * shown), s.tabBevel);
    // a chevron down in it, under the mouse: the bar comes down
    if (grown > 0.05f) {
        const float cx = x + width / 2, cy = height / 2 + 0.5f;
        const Point chevron[] = {{cx - 3.5f, cy - 1.5f}, {cx, cy + 2}, {cx + 3.5f, cy - 1.5f}};
        p.drawPolyline(chevron, 1.3f, withAlpha(s.text, grown * shown));
    }
    p.popClip();
}

void DockTabs::onPreviewMouse(MouseEvent& event) {
    if (event.type == MouseEventType::Press || event.type == MouseEventType::Wheel)
        finishPageDrop();
    if (!barGone())
        return;
    const bool over = revealCorner().contains(event.position);
    if (over != cornerHovered_) {
        cornerHovered_ = over;
        const UiContext* ui = context();
        cornerGrown_.animateTo(scheduler(), over ? 1.0f : 0.0f, ui ? Duration(ui->theme.motion.fast) : Duration::zero());
        invalidatePaint();
    }
    // pressed: the bar back (before the panel under it gets the press)
    if (over && event.type == MouseEventType::Press && event.button == platform::MouseButton::Left) {
        event.handled = true;
        setTabBarHidden(false);
    }
}

void DockTabs::onHoverChanged(bool hovered) {
    if (!hovered && cornerHovered_) {
        cornerHovered_ = false;
        const UiContext* ui = context();
        cornerGrown_.animateTo(scheduler(), 0.0f, ui ? Duration(ui->theme.motion.fast) : Duration::zero());
        invalidatePaint();
    }
}

Rect DockSplit::paneCell(Widget& pane, Rect cell) const {
    if (auto* owner = enclosingArea(*this))
        return owner->paneCell(pane, cell);
    return cell;
}

void DockSplit::onRootChanged() {
    onStyleChanged();
}

void DockSplit::onStyleChanged() {
    if (const UiContext* ui = context())
        setStyle(ui->theme.dock.splitter);
}

// ---- the area ----

void DockArea::setLandingMotion(std::optional<LandingMotion> motion) {
    group_->landing = motion;
}

void DockArea::setRisingMotion(std::optional<RisingMotion> motion) {
    group_->rising = motion;
}

DockArea::DockArea(DockScope scope) : group_(std::make_shared<DockGroup>()), scope_(scope) {
    group_->home = this;
    group_->areas.push_back(this);
}

DockArea::~DockArea() {
    if (drag_ && drag_->system)
        if (DockingHost* h = host())
            h->cancelSystemDrag();
    std::erase(group_->areas, this);
    if (group_->home != this)
        return;
    // the floating windows go above another area of the group (another window's, for Global), or go, their panels too
    group_->home = homeFor();
    if (DockArea* home = group_->home) {
        home->showFloating(home->visibleInTree());
        return;
    }
    if (group_->host) {
        for (DockArea* area : group_->areas) {
            if (const UiRoot* r = area->root())
                group_->host->closeWindow(*r);
        }
    }
}

DockArea* DockArea::homeFor() const {
    DockingHost* h = group_->host;
    DockArea* found = nullptr;
    for (DockArea* area : group_->areas) {
        const UiRoot* r = area->root();
        if (area->floating_ || !r || (h && h->closing(*r)))
            continue;
        if (area == group_->home)
            return area;        // the home stays, when it can
        found = found ? found : area;
    }
    return found;
}

Rect DockArea::guide(const Widget& node, DockSide side) {
    return guideOf(node, side);
}

bool DockArea::inGroup(const DockArea* area) const {
    return std::find(group_->areas.begin(), group_->areas.end(), area) != group_->areas.end();
}

void DockArea::setCenter(std::unique_ptr<Widget> center) {
    GLW_EXPECTS(center && !center_ && !node());
    // its room kept: the splits around it do not take it below this
    const Size own = center->minimumSize();
    center->setMinimumSize({std::max(own.width, centerMinimum.width), std::max(own.height, centerMinimum.height)});
    center_ = &addChild(std::move(center), 0);
}

DockTabs& DockArea::setCenterStack() {
    setCenter(std::make_unique<DockTabs>());
    return *centerStack();
}

void DockArea::setCenterFixed(bool fixed) {
    if (fixed == centerFixed_)
        return;
    centerFixed_ = fixed;
    if (DockTabs* documents = centerStack())
        documents->rebuildTools();          // its float button: there or not
}

bool DockArea::fixedStack(const DockTabs* tabs) const {
    return centerFixed_ && tabs && tabs == centerStack();
}

DockTabs* DockArea::centerStack() const {
    return dynamic_cast<DockTabs*>(center_);
}

DockTabs* DockArea::firstSideTabs() const {
    DockTabs* found = nullptr;
    if (Widget* n = node())
        forEachTabs(*n, [&](DockTabs& tabs) { found = found || &tabs == center_ ? found : &tabs; });
    return found;
}

std::unique_ptr<DockArea> DockArea::makeSibling(std::unique_ptr<Widget> center) {
    auto area = std::make_unique<DockArea>(scope_);
    area->group_ = group_;              // its own group goes with it
    group_->areas.push_back(area.get());
    if (center)
        area->setCenter(std::move(center));
    return area;
}

DockingHost* DockArea::host() const {
    const UiContext* ui = context();
    return ui ? ui->docking : nullptr;
}

bool DockArea::placesWindows() const {
    DockingHost* h = host();
    return h && h->placesWindows();
}

std::size_t DockArea::panelCount() const {
    std::size_t count = 0;
    if (Widget* n = node())
        forEachTabs(*n, [&](DockTabs& tabs) { count += tabs.count(); });
    return count;
}

DockArea* DockArea::home() const {
    return group_->home;
}

std::vector<DockArea*> DockArea::floatingAreas() const {
    std::vector<DockArea*> areas;
    for (DockArea* area : group_->areas) {
        if (area->floating_)
            areas.push_back(area);
    }
    return areas;
}

Widget* DockArea::node() const {
    return children().empty() || children().front().get() == buttons_ ? nullptr : children().front().get();
}

DockTabs* DockArea::firstTabs() const {
    DockTabs* found = nullptr;
    if (Widget* n = node())
        forEachTabs(*n, [&](DockTabs& tabs) { found = found ? found : &tabs; });
    return found;
}

DockTabs* DockArea::tabsOf(std::string_view id) const {
    DockTabs* found = nullptr;
    for (const DockArea* area : group_->areas) {
        if (Widget* n = area->node())
            forEachTabs(*n, [&](DockTabs& tabs) { found = !found && tabs.indexOf(id) ? &tabs : found; });
    }
    return found;
}

bool DockArea::renamePanel(std::string_view id, std::string newId, LocalizedText title) {
    DockTabs* tabs = tabsOf(id);
    if (!tabs || (newId != id && tabsOf(newId)))
        return false;
    tabs->renamePanel(*tabs->indexOf(id), std::move(newId), std::move(title));
    return true;
}

std::vector<std::string> DockArea::panelIds() const {
    std::vector<std::string> ids;
    for (const DockArea* area : group_->areas) {
        if (Widget* n = area->node()) {
            forEachTabs(*n, [&](DockTabs& tabs) {
                for (std::size_t i = 0; i < tabs.count(); ++i)
                    ids.push_back(tabs.panelId(i));
            });
        }
    }
    return ids;
}

DockTabs& DockArea::addToolBar(std::string id, LocalizedText title, std::unique_ptr<ToolBar> toolbar, Widget* nextTo, DockSide side, float share, bool closable) {
    GLW_EXPECTS(toolbar);
    toolbar->setWrapping(true);
    return addPanel({.id = std::move(id), .title = std::move(title), .content = std::move(toolbar), .closable = closable, .scope = scope_}, nextTo, side, share);
}

DockTabs& DockArea::addPanel(DockPanel panel, Widget* nextTo, DockSide side, float share) {
    GLW_EXPECTS(panel.scope == scope_);     // a panel goes only into areas of its scope
    auto* stack = dynamic_cast<DockTabs*>(nextTo);
    const auto* toolbar = dynamic_cast<ToolBar*>(panel.content.get());
    if (side == DockSide::Center) {
        DockTabs* destination = stack ? stack : firstSideTabs();
        if (destination && (destination->toolbarOnly() || (toolbar && toolbar->wrapping()))) {
            nextTo = destination;
            stack = destination;
            side = DockSide::Bottom;
        }
    }
    GLW_EXPECTS(!nextTo || stack || (center_ && nextTo == center_));
    DockArea* owner = nextTo ? enclosingArea(*nextTo) : this;
    const bool instantTab = side == DockSide::Center && !panel.animatePageChange && stack;
    if (!instantTab && owner && owner->context())
        owner->beginReflow(owner->context()->theme.dock.landing);
    // Open a new split from the outside edge of its target as its neighbours yield space.
    const auto openBeside = [&](Widget& target, DockSide edge) -> DockTabs& {
        std::optional<Rect> start;
        if (owner && owner->reflow_.running() && target.size().width > 0 && target.size().height > 0) {
            const Point p = owner->mapFromRoot(target.mapToRoot({}));
            Rect cell{p.x, p.y, target.size().width, target.size().height};
            if (edge == DockSide::Top || edge == DockSide::Bottom) {
                if (edge == DockSide::Bottom)
                    cell.y = cell.bottom();
                cell.height = 0;
            } else {
                if ((edge == DockSide::End) != target.parent()->rightToLeft())
                    cell.x = cell.right();
                cell.width = 0;
            }
            start = cell;
        }
        DockTabs& added = insertBeside(std::move(panel), target, edge, share);
        if (start) {
            added.previousCell_ = start;
            added.previousPage_ = added.panelContent(added.active());
        }
        return added;
    };
    // a center stack takes it as a tab; beside the center otherwise
    if (DockTabs* documents = centerStack(); documents && nextTo == center_ && side == DockSide::Center) {
        documents->add(std::move(panel));
        return *documents;
    }
    if (center_ && nextTo == center_)
        return openBeside(*center_, side == DockSide::Center ? DockSide::End : side);
    if (center_ && !firstSideTabs() && (side == DockSide::Center || !nextTo))
        return openBeside(*node(), side == DockSide::Center ? DockSide::End : side);
    if (!node()) {
        auto& tabs = static_cast<DockTabs&>(addChild(std::make_unique<DockTabs>(), 0));     // under the window buttons
        tabs.add(std::move(panel));
        return tabs;
    }
    if (side == DockSide::Center) {
        DockTabs& tabs = stack ? *stack : *firstSideTabs();
        tabs.add(std::move(panel));
        return tabs;
    }
    return openBeside(stack ? static_cast<Widget&>(*stack) : *node(), side);
}

DockTabs& DockArea::insertBeside(DockPanel panel, Widget& target, DockSide side, float share) {
    const Orientation orientation = side == DockSide::Start || side == DockSide::End ? Orientation::Horizontal : Orientation::Vertical;
    const bool before = side == DockSide::Start || side == DockSide::Top;
    share = std::clamp(share, 0.05f, 0.95f);
    auto created = std::make_unique<DockTabs>();
    DockTabs& tabs = *created;
    tabs.add(std::move(panel));

    Widget* parent = target.parent();
    const float targetShare = target.stretch() > 0 ? target.stretch() : 1.0f;
    if (auto* split = dynamic_cast<DockSplit*>(parent); split && split->orientation() == orientation) {
        // a split of that way already: a pane more in it, taking its share from the target's
        const std::size_t at = indexIn(*split, target) + (before ? 0 : 1);
        created->setStretch(targetShare * share);
        target.setStretch(targetShare * (1 - share));
        split->addChild(std::move(created), at);
        return tabs;
    }
    // the target becomes a split of itself and the new stack, where it was
    const std::size_t at = indexIn(*parent, target);
    auto split = std::make_unique<DockSplit>(orientation);
    split->setStretch(targetShare);
    std::unique_ptr<Widget> moved = parent->removeChild(target);
    moved->setStretch(1 - share);
    created->setStretch(share);
    if (before) {
        split->addChild(std::move(created));
        split->addChild(std::move(moved));
    } else {
        split->addChild(std::move(moved));
        split->addChild(std::move(created));
    }
    parent->addChild(std::move(split), at);
    return tabs;
}

void DockArea::prune(DockTabs& tabs) {
    if (tabs.count() > 0)
        return;
    if (const DockArea* a = tabs.area(); a && a->center_ == &tabs)
        return;         // a center stack stays, its room kept
    Widget* parent = tabs.parent();
    parent->removeChild(tabs);
    auto* split = dynamic_cast<DockSplit*>(parent);
    if (!split || split->children().size() != 1)
        return;
    // a split of one gives way to it, with its share
    Widget* grandparent = split->parent();
    const std::size_t at = indexIn(*grandparent, *split);
    std::unique_ptr<Widget> only = split->removeChild(*split->children().front());
    only->setStretch(split->stretch());
    grandparent->removeChild(*split);
    grandparent->addChild(std::move(only), at);
}

std::unique_ptr<Widget> DockArea::removePanel(std::string_view id) {
    DockTabs* tabs = tabsOf(id);
    if (!tabs)
        return nullptr;
    DockArea* from = tabs->area();
    from->beginReflow(tabs->style().rising);
    DockPanel panel = tabs->take(*tabs->indexOf(id));
    prune(*tabs);
    from->closeIfEmpty();
    return std::move(panel.content);
}

DockTabs& DockArea::reopenPanel(DockPanel panel) {
    GLW_EXPECTS(panel.scope == scope_);
    DockTabs& tabs = placeBack(std::move(panel));
    if (tabs.toolbarOnly()) tabs.rise();
    return tabs;
}

bool DockArea::hasRememberedPlacement(std::string_view id) const {
    return group_->places.contains(id);
}

void DockArea::closePanel(std::string_view id) {
    auto close = [this, id = std::string(id)] {
        DockTabs* tabs = tabsOf(id);
        if (!tabs)
            return;
        DockArea* handling = group_->home ? group_->home : this;
        if (handling->onPanelClosing_) handling->onPanelClosing_(id);
        if (!tabs->area()->floating() && !tabs->area()->fixedStack(tabs)) rememberPlace(*tabs, id);
        DockArea* from = tabs->area();
        from->beginReflow(tabs->style().rising);
        DockPanel panel = tabs->take(*tabs->indexOf(id));
        prune(*tabs);
        from->closeIfEmpty();
        // the home's handler, for a panel of a floating window too
        if (handling->onPanelClosed_)
            handling->onPanelClosed_(std::move(panel));
    };
    if (UiRoot* r = root())
        r->defer(std::move(close));
    else
        close();
}

void DockArea::move(const std::string& id, Widget& target, DockSide side, bool raise, float share) {
    DockTabs* source = tabsOf(id);
    auto* stack = dynamic_cast<DockTabs*>(&target);
    auto* emptyArea = dynamic_cast<DockArea*>(&target);
    if (source && emptyArea && emptyArea->vacantRoom() && side == DockSide::Center) {
        auto* from = source->area();
        const auto* targetRoot = target.root();
        const auto room = *emptyArea->vacantRoom();
        auto panel = source->take(*source->indexOf(id));
        DockSide edge = DockSide::Center;
        if (emptyArea->node()) {
            const bool narrow = room.width < emptyArea->size().width * 0.75f;
            edge = narrow ? ((room.center().x > emptyArea->size().width / 2) != emptyArea->rightToLeft() ? DockSide::End : DockSide::Start) :
                (room.center().y > emptyArea->size().height / 2 ? DockSide::Bottom : DockSide::Top);
        }
        emptyArea->addPanel(std::move(panel), nullptr, edge, 0.8f);
        prune(*source);
        from->closeIfEmpty();
        if (auto* h = group_->host; raise && h && targetRoot && targetRoot != root()) h->raiseWindow(*targetRoot);
        return;
    }
    if (!source || (side == DockSide::Center && (!stack || stack == source || stack->toolbarOnly() || source->toolbarOnly())))
        return;
    if (stack == source && source->count() == 1)
        return;             // beside itself: where it is
    DockArea* from = source->area();
    // the target's window, read now: the target may go with what the panel leaves (a split of one giving way to the rest)
    const UiRoot* targetRoot = target.root();
    DockPanel panel = source->take(*source->indexOf(id));
    if (side == DockSide::Center)
        stack->add(std::move(panel));
    else
        insertBeside(std::move(panel), target, side, share);
    prune(*source);         // after: a split it leaves may give way to the target
    from->closeIfEmpty();
    if (DockingHost* h = group_->host; raise && h && targetRoot && targetRoot != root())
        h->raiseWindow(*targetRoot);
}

DockArea* DockArea::floatPanels(const std::vector<std::string>& ids, const std::string& shown, Point position, Size size, bool focus) {
    if (ids.empty())
        return nullptr;
    DockArea* floated = floatPanel(ids.front(), position, size, focus);
    DockTabs* stack = floated ? floated->tabsOf(ids.front()) : nullptr;
    if (!stack)
        return floated;
    for (std::size_t i = 1; i < ids.size(); ++i)
        move(ids[i], *stack, DockSide::Center, false);      // its window not raised: a drag may go on
    if (const auto index = stack->indexOf(shown))
        stack->setActive(*index);
    stack->rise();
    return floated;
}

void DockArea::toggleFloating(std::string_view id) {
    if (fixedStack(tabsOf(id)))
        return;             // a document of a fixed center: it stays
    auto apply = [this, id = std::string(id)] {
        DockTabs* tabs = tabsOf(id);
        DockingHost* h = group_->host;
        const UiRoot* r = tabs ? tabs->root() : nullptr;
        if (!r || !h)
            return;
        DockArea* from = tabs->area();
        if (from->floating_) {
            // back to the area its window belongs to, where it was there (its first stack, where that is gone)
            DockArea* to = homeFor();
            if (!to || !to->root())
                return;
            const auto index = *tabs->indexOf(id);
            const auto was = landingRect(*tabs, to->root());
            auto previous = previousLayout(*tabs, index, to->root());
            const auto contentWas = landingRect(*tabs->panelContent(index), to->root());
            from->beginReflow(tabs->style().landing);
            if (to != from)
                to->beginReflow(tabs->style().landing);
            DockPanel panel = tabs->take(*tabs->indexOf(id));
            prune(*tabs);
            DockTabs& landed = to->placeBack(std::move(panel));
            const bool whole = landed.count() == 1;
            landed.land(whole ? was : contentWas, whole, std::move(previous));
            from->closeIfEmpty();
            h->raiseWindow(*to->root());
            return;
        }
        // by where its stack is, a little in from its corner, as large
        const Point position = h->toScreen(*r, tabs->mapToRoot({24, 24}));
        floatPanels({id}, id, position, floatingSize(*tabs), true);
    };
    if (UiRoot* r = root())
        r->defer(std::move(apply));
    else
        apply();
}

void DockArea::move(const std::vector<std::string>& ids, const std::string& shown, Widget& target, DockSide side, float share) {
    movePanels(ids, shown, target, side, share, std::nullopt);
}

void DockArea::movePanels(const std::vector<std::string>& ids, const std::string& shown, Widget& target, DockSide side, float share,
                          std::optional<Point> localDrop, float extent) {
    if (ids.empty())
        return;
    DockTabs* source = tabsOf(shown);
    const bool docking = source && (source != &target || (side != DockSide::Center && source->count() > ids.size()));
    const bool horizontal = splitsHorizontally(side);
    const UiRoot* destination = target.root();
    const auto was = docking ? landingRect(*source, destination) : std::nullopt;
    auto previous = docking ? previousLayout(*source, *source->indexOf(shown), destination) : DockTabs::PreviousLayout{};
    previous.localDrop = localDrop;
    const auto contentWas = docking ? landingRect(*source->panelContent(*source->indexOf(shown)), destination) : std::nullopt;
    if (docking) {
        DockArea* from = source->area();
        from->beginReflow(source->style().landing);
        if (auto* to = enclosingArea(target); to && to != from)
            to->beginReflow(source->style().landing);
    }
    move(ids.front(), target, side, true, share);
    for (std::size_t i = 1; i < ids.size(); ++i) {
        if (DockTabs* into = tabsOf(ids.front()))
            move(ids[i], *into, DockSide::Center);
    }
    if (DockTabs* stack = tabsOf(shown)) {
        stack->setActive(*stack->indexOf(shown));
        if (docking) {
            const bool whole = stack->count() == ids.size();
            stack->land(whole ? was : contentWas, whole, std::move(previous));
            if (extent > 0) {
                if (auto* split = dynamic_cast<DockSplit*>(stack->parent()); split && stack->root()) {
                    // Removing the source may have enlarged the target's split.
                    stack->root()->layout();
                    const auto margin = stack->margin();
                    const float outer = horizontal ? margin.horizontal() : margin.vertical();
                    if (std::abs(along(stack->size(), horizontal) - extent) > 1)
                        split->resizePane(*stack, extent + outer);
                }
            }
        }
    }
}

void DockArea::rememberPlace(const DockTabs& source, const std::string& id) {
    const std::optional<std::size_t> index = source.indexOf(id);
    if (!index)
        return;
    DockGroup::Place place;
    place.tabBarHidden = source.tabBarHidden();
    if (source.count() > 1) {
        // in its stack, by a panel staying in it
        place.stackmate = source.panelId(*index > 0 ? *index - 1 : *index + 1);
        place.index = *index;
    } else if (const auto* split = dynamic_cast<const DockSplit*>(source.parent()); split && split->children().size() > 1) {
        // alone in its stack, which goes: beside what is beside it in its split (before it or after it), its share kept
        const std::size_t at = indexIn(*split, source);
        const std::size_t other = at > 0 ? at - 1 : at + 1;
        Widget& sibling = *split->children()[other];
        const bool after = at > other;
        place.side = split->orientation() == Orientation::Horizontal ? (after ? DockSide::End : DockSide::Start)
                                                                     : (after ? DockSide::Bottom : DockSide::Top);
        // as much of their room as it showed (by their stretches, where they were not laid out)
        const bool across = split->orientation() == Orientation::Horizontal;
        float mine = across ? source.size().width : source.size().height, theirs = across ? sibling.size().width : sibling.size().height;
        if (mine <= 0 || theirs <= 0) {
            mine = source.stretch() > 0 ? source.stretch() : 1.0f;
            theirs = sibling.stretch() > 0 ? sibling.stretch() : 1.0f;
        }
        place.share = mine / (mine + theirs);
        if (split->children().size() > 2)
            place.stretch = source.stretch() > 0 ? source.stretch() : 1.0f;
        const Widget* anchor = nullptr;
        for (const Widget* w = center_; w; w = w->parent()) {
            if (w == &sibling) {
                place.besideCenter = true;
                anchor = center_;
                break;
            }
        }
        if (!anchor) {
            forEachTabs(sibling, [&](DockTabs& tabs) {
                if (!anchor && tabs.count() > 0) {
                    place.beside = tabs.panelId(0);
                    anchor = &tabs;
                }
            });
        }
        if (!anchor)
            return;
        for (const Widget* w = anchor; w != &sibling; w = w->parent())
            ++place.siblingDepth;
    } else {
        group_->places.erase(id);
        return;         // alone in its area: wherever it goes
    }
    group_->places[id] = std::move(place);
}

DockTabs& DockArea::placeBack(DockPanel panel) {
    const auto it = group_->places.find(panel.id);
    if (it == group_->places.end())
        return addPanel(std::move(panel));
    const DockGroup::Place place = it->second;
    group_->places.erase(it);
    if (!place.stackmate.empty()) {
        if (DockTabs* mate = tabsOf(place.stackmate)) {
            mate->add(std::move(panel), place.index);
            return *mate;
        }
    }
    Widget* target = place.besideCenter ? center_ : place.beside.empty() ? nullptr : tabsOf(place.beside);
    if (!target || target->root() != root())
        return addPanel(std::move(panel));
    for (std::size_t depth = 0; depth < place.siblingDepth; ++depth) {
        auto* split = dynamic_cast<DockSplit*>(target->parent());
        if (!split) break;
        target = split;
    }
    const float kept = target->stretch();
    DockTabs& placed = insertBeside(std::move(panel), *target, place.side, place.share);
    placed.setTabBarHidden(place.tabBarHidden);
    if (place.stretch > 0 && placed.parent() == target->parent()) {
        // into the split it left, which stayed: as it was there, the others too (their room not shared again)
        target->setStretch(kept);
        placed.setStretch(place.stretch);
    }
    return placed;
}

bool DockArea::reorderTo(Point point) {
    if (!drag_ || drag_->window || drag_->ids.size() != 1 || !drag_->source)
        return false;
    DockTabs& source = *drag_->source;
    const Point o = source.mapToRoot({});
    if (!Rect{o.x, o.y - tearReach, source.size().width, source.barHeight() + 2 * tearReach}.contains(point))
        return false;
    // after the tabs whose middle it is past (along the bar's way)
    const std::optional<std::size_t> from = source.indexOf(drag_->ids.front());
    if (!from || source.count() < 2)
        return true;
    // where they are now: a move just made rebuilt its tabs, not laid out yet (the mouse let go before a frame)
    if (UiRoot* r = source.root())
        r->layout();
    const bool rtl = source.rightToLeft();
    std::size_t to = 0;
    const auto& tabs = source.bar_->children();
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        if (i == *from)
            continue;
        const float middle = tabs[i]->mapToRoot({tabs[i]->size().width / 2, 0}).x;
        if (rtl ? point.x < middle : point.x > middle)
            ++to;
    }
    source.moveTab(*from, std::min(to, source.count() - 1));
    return true;
}

DockTabs::PreviousLayout DockArea::previousLayout(const DockTabs& stack, std::size_t index, const UiRoot* destination) const {
    DockTabs::PreviousLayout previous;
    const auto* ui = stack.context();
    const UiRoot* r = stack.root();
    if (!r || !destination || !ui || ui->theme.dock.landing.count() <= 0 ||
        !ui->scheduler || !ui->scheduler->animationsEnabled())
        return previous;
    if (index < stack.bar_->children().size())
        previous.tab = landingRect(*stack.bar_->children()[index], destination);

    const Size window = r->size();
    const Widget& page = *stack.panelContent(index);
    if (!ui->theme.reliefBricks ||
        ui->theme.dock.transition != DockTransition::Standard || window.width <= 0 || window.height <= 0 ||
        !page.visibleInTree())
        return previous;
    previous.window = landingRect({0, 0, window.width, window.height}, r, destination);
    if (!previous.window)
        return previous;

    const auto remember = [&](auto& visit, const Widget& widget) -> void {
        if (!widget.visible()) return;
        const Size size = widget.size();
        const Rect box = widget.transformToRoot().map(Rect{0, 0, size.width, size.height});
        if (box.empty()) return;
        previous.controls.emplace(&widget, Rect{box.x / window.width, box.y / window.height,
                                                 box.width / window.width, box.height / window.height});
        if (isChart(widget) || isItemViewport(widget)) return;
        for (const auto& child : widget.children()) visit(visit, *child);
    };
    remember(remember, page);
    return previous;
}

std::optional<Rect> DockArea::landingRect(const Widget& widget, const UiRoot* destination) const {
    const Size size = widget.size();
    return landingRect(widget.transformToRoot().map(Rect{0, 0, size.width, size.height}), widget.root(), destination);
}

std::optional<Rect> DockArea::landingRect(Rect local, const UiRoot* source, const UiRoot* destination) const {
    if (!source || !destination || local.empty())
        return std::nullopt;
    if (source == destination)
        return local;
    const DockingHost* h = group_->host;
    if (!h || !h->placesWindows())
        return std::nullopt;
    const Point first = h->toScreen(*source, {local.left(), local.top()});
    const Point last = h->toScreen(*source, {local.right(), local.bottom()});
    const Point origin = h->toScreen(*destination, {});
    constexpr float span = 256;
    const Point extent = h->toScreen(*destination, {span, span}) - origin;
    if (extent.x <= 0 || extent.y <= 0)
        return std::nullopt;
    const float sx = span / extent.x, sy = span / extent.y;
    return Rect{(first.x - origin.x) * sx, (first.y - origin.y) * sy,
                (last.x - first.x) * sx, (last.y - first.y) * sy};
}

DockArea* DockArea::floatPanel(const std::string& id, Point position, Size size, bool focus) {
    DockingHost* h = host();
    DockTabs* source = tabsOf(id);
    if (!h || !source)
        return nullptr;
    DockArea* from = source->area();
    from->beginReflow(source->style().rising);
    if (!from->floating_)
        from->rememberPlace(*source, id);       // docked back by its window's button: there again
    if (source->toolbarOnly()) {
        const auto& toolbar = static_cast<const ToolBar&>(*source->panelContent(*source->indexOf(id)));
        const bool vertical = toolbar.dockedVertically();
        const float preferred = vertical ? toolbar.sizeHint().width : toolbar.sizeHint().height;
        const auto margins = toolbar.margin();
        if (vertical) size.width = std::max(size.width, toolbar.size().height + margins.horizontal() + 2);
        const float frame = 2 * context()->theme.frame.contentInset;
        size.height = std::max(toolbar.leastSize().height, preferred) + margins.vertical() + source->style().tabHeight + 1 + frame;
    }
    DockPanel panel = source->take(*source->indexOf(id));
    prune(*source);
    std::unique_ptr<DockArea> area = makeSibling(nullptr);
    area->floating_ = true;
    LocalizedText title = panel.title;
    area->addPanel(std::move(panel));
    DockArea* floated = area.get();
    // above the window it was in (the home's, from a floating one)
    const DockArea* above = !from->floating_ ? from : group_->home ? group_->home : this;
    const UiRoot* owner = above->root();
    h->openWindow({.title = std::move(title),
                   .content = std::move(area),
                   .titleCenter = nullptr,
                   .position = position,
                   .size = size,
                   .owner = owner,
                   .titleBar = false,
                   .focus = focus});
    from->closeIfEmpty();
    return floated;
}

void DockArea::closeIfEmpty() {
    if (floating_ && !node() && group_->host) {
        if (const UiRoot* r = root())
            group_->host->closeWindow(*r);
    }
}

void DockArea::showFloating(bool visible) {
    DockingHost* h = group_->host;
    const UiRoot* r = root();
    if (!h || !r || floating_ || group_->home != this)
        return;
    for (DockArea* area : group_->areas) {
        if (const UiRoot* window = area->floating_ ? area->root() : nullptr) {
            h->setWindowOwner(*window, r);
            h->setWindowVisible(*window, visible);
        }
    }
}

void DockArea::onRootChanged() {
    if (DockingHost* h = host())
        group_->host = h;
    if (root())
        showFloating(visibleInTree());
    makeButtons();
}

void DockArea::onStyleChanged() {
    makeButtons();
}

bool DockArea::maximizable() const {
    if (!floating_ || !node()) return true;
    bool onlyToolbars = true;
    forEachTabs(*const_cast<Widget*>(node()), [&](const DockTabs& tabs) { onlyToolbars = onlyToolbars && tabs.toolbarOnly(); });
    return !onlyToolbars;
}

void DockArea::makeButtons() {
    const UiContext* ui = context();
    if (!floating_ || !ui)
        return;
    const bool atStart = ui->theme.frame.buttonsAtStart;
    const auto order = !maximizable() ? std::vector{WindowButtonKind::Close} :
        atStart ? std::vector{WindowButtonKind::Close, WindowButtonKind::Maximize} :
            std::vector{WindowButtonKind::Maximize, WindowButtonKind::Close};
    if (buttons_ && buttons_->children().size() == order.size()) {
        bool same = true;
        for (std::size_t i = 0; i < order.size(); ++i)
            same = same && static_cast<const WindowButton&>(*buttons_->children()[i]).kind() == order[i];
        if (same) return;
    }
    if (buttons_) removeChild(*buttons_);
    auto buttons = std::make_unique<Widget>();
    buttons->setLayout(std::make_unique<StackLayout>(Orientation::Horizontal));
    buttons->setHitTestVisible(false);
    for (auto kind : order) buttons->add(std::make_unique<WindowButton>(kind));
    buttons_ = &addChild(std::move(buttons));       // last: over the node
}

Size DockArea::greatestSize(Size available) const {
    if (!floating_) return maximumSize();
    const auto* tree = node();
    if (!tree) return maximumSize();
    const auto inset = padding();
    const auto margin = tree->margin();
    const auto limit = tree->greatestSize({std::max(0.0f, available.width - inset.horizontal() - margin.horizontal()),
        std::max(0.0f, available.height - inset.vertical() - margin.vertical())});
    return {std::min(maximumSize().width, limit.width + inset.horizontal() + margin.horizontal()),
        std::min(maximumSize().height, limit.height + inset.vertical() + margin.vertical())};
}

Size DockArea::leastSize() const {
    Size least = minimumSize();
    if (const Widget* n = node()) {
        const Size tree = n->leastSize();
        const Insets m = n->margin(), p = padding();
        least.width = std::max(least.width, tree.width + m.horizontal() + p.horizontal());
        least.height = std::max(least.height, tree.height + m.vertical() + p.vertical());
    }
    return least;
}

void DockArea::beginReflow(std::chrono::milliseconds duration) {
    Widget* tree = node();
    const UiContext* ui = context();
    if (!tree || size().width <= 0 || size().height <= 0 || !ui || !ui->scheduler || !ui->scheduler->animationsEnabled() ||
        duration.count() <= 0 || !visibleInTree())
        return;
    const auto oldCell = [&](Widget& pane) -> std::optional<Rect> {
        const Size size = pane.size();
        if (size.width <= 0 || size.height <= 0 || !pane.visible())
            return std::nullopt;
        const Insets m = pane.margin();
        const Point p = mapFromRoot(pane.mapToRoot({}));
        return Rect{p.x - (pane.parent()->rightToLeft() ? m.end : m.start), p.y - m.top,
                    size.width + m.horizontal(), size.height + m.vertical()};
    };
    forEachTabs(*tree, [&](DockTabs& tabs) {
        tabs.previousCell_ = oldCell(tabs);
        tabs.previousPage_ = tabs.count() ? tabs.panelContent(tabs.active()) : nullptr;
        tabs.blendPages_ = !tabs.count() || tabs.entries_[tabs.active()].animatePageChange;
        tabs.resizing_ = false;
        tabs.parent()->invalidateLayout();
    });
    previousCenterCell_ = center_ ? oldCell(*center_) : std::nullopt;
    centerResizing_ = false;
    reflow_.set(0);
    if (ui->theme.reliefBricks) {
        // Give the neighbour time to yield as the other panel lands, then settle first.
        const auto settle = std::min(duration * 2 / 3, std::chrono::milliseconds(460));
        reflow_.animateTo(ui->scheduler, 1, settle, Easing::InOutCubic);
    } else {
        reflow_.animateTo(ui->scheduler, 1, std::min(duration * 3 / 4, std::chrono::milliseconds(200)), Easing::OutCubic);
    }
}

Rect DockArea::paneCell(Widget& pane, Rect cell) {
    if (!reflow_.running())
        return cell;
    auto* tabs = dynamic_cast<DockTabs*>(&pane);
    // The landing frame and page are drawn from their final layout. Other panes reflow.
    if (tabs && tabs->arrivalTarget_ && tabs->motion_.stages) return cell;
    if (!tabs && &pane != center_)
        return cell;
    const auto& before = tabs ? tabs->previousCell_ : previousCenterCell_;
    if (!before)
        return cell;
    const Point p = pane.parent()->mapFromRoot(mapToRoot({before->x, before->y}));
    const Rect from{p.x, p.y, before->width, before->height};
    bool& resizing = tabs ? tabs->resizing_ : centerResizing_;
    resizing = from != cell;
    if (!resizing)
        return cell;
    const float t = reflow_.value();
    return {std::lerp(from.x, cell.x, t), std::lerp(from.y, cell.y, t),
            std::lerp(from.width, cell.width, t), std::lerp(from.height, cell.height, t)};
}

void DockArea::reflowStepped() {
    if (Widget* tree = node()) {
        forEachTabs(*tree, [&](DockTabs& tabs) {
            if (tabs.resizing_)
                tabs.parent()->invalidateLayout();
            if (!reflow_.running()) {
                tabs.previousCell_.reset();
                tabs.previousPage_ = nullptr;
                tabs.resizing_ = false;
            }
        });
    }
    if (center_ && centerResizing_)
        center_->parent()->invalidateLayout();
    if (!reflow_.running()) {
        previousCenterCell_.reset();
        centerResizing_ = false;
    }
    invalidatePaint();
}

void DockArea::arrangeContent(const Rect& content) {
    makeButtons();
    const bool rtl = rightToLeft();
    Widget* n = node();
    if (n) {
        auto cell = content;
        const auto hint = n->sizeHint();
        if (!floating_ && n->horizontalSizePolicy() == SizePolicy::Preferred) cell.width = std::min(cell.width, std::max(n->leastSize().width, hint.width));
        if (!floating_ && n->verticalSizePolicy() == SizePolicy::Preferred) cell.height = std::min(cell.height, std::max(n->leastSize().height, hint.height));
        arrangeInCell(*n, paneCell(*n, cell), rtl);
    }
    if (!buttons_)
        return;
    // the buttons at the top, at the side of the system (mirrored with the direction), as high as a tab bar
    const UiContext* ui = context();
    const bool left = (ui && ui->theme.frame.buttonsAtStart) != rtl;
    const float height = ui ? ui->theme.dock.tabHeight : 30.0f;
    const float width = std::min(buttons_->measure({unbounded, height}).width, content.width);
    buttons_->arrange({left ? content.x : content.right() - width, content.y, width, height});
    // the stacks along the top drag the window; the one under the buttons leaves them room
    if (!n)
        return;
    const Point origin = mapToRoot({});
    forEachTabs(*n, [&](DockTabs& tabs) {
        const Point at = tabs.mapToRoot({}) - origin;
        const bool top = at.y <= content.y + 0.5f;
        const bool under = top && (left ? at.x <= content.x + 0.5f : at.x + tabs.size().width >= content.right() - 0.5f);
        tabs.setTitleArea(top, under ? width : 0.0f, left);
    });
}

void DockArea::onVisibleChanged(bool visible) {
    showFloating(visible);
}

void DockArea::onWindowClosing() {
    // a floating window closed by the user (its home stays): its panels closed, as by their tabs' close buttons (the
    // application told: onPanelClosed), those that cannot be (or with no one to tell) back to the area they came from;
    // a window closed (with a Global area): its panels go to another window's; all of them closing (quitting): they go
    // with them
    if (!floating_ && group_->home == this) {
        // the floating windows go above another window, when there is one; otherwise they go with this area
        if (DockArea* other = homeFor()) {
            group_->home = other;
            other->showFloating(other->visibleInTree());
        }
    }
    DockArea* to = homeFor();
    if (!to || to == this || (!floating_ && scope_ != DockScope::Global))
        return;
    DockArea* handling = group_->home ? group_->home : to;
    while (DockTabs* tabs = firstTabs()) {
        while (tabs->count() > 0) {
            if (floating_ && tabs->entries_[0].closable && handling->onPanelClosed_ && handling->onPanelClosing_)
                handling->onPanelClosing_(tabs->panelId(0));
            DockPanel panel = tabs->take(0);
            if (floating_ && panel.closable && handling->onPanelClosed_)
                handling->onPanelClosed_(std::move(panel));
            else
                to->addPanel(std::move(panel));
        }
        prune(*tabs);
    }
}

// ---- dragging ----

std::pair<Widget*, DockArea*> DockArea::nodeAt(const UiRoot& root, Point point) const {
    // up from what is under the mouse: past the stacks of other groups (a major tab's, in a window's center)
    for (Widget* w = root.widgetAt(point); w; w = w->parent()) {
        if (auto* tabs = dynamic_cast<DockTabs*>(w); tabs && inGroup(tabs->area()))
            return {tabs, tabs->area()};
        for (DockArea* area : group_->areas) {
            if (area->center_ == w)
                return {w, area};
            if (area == w)
                return {nullptr, area};     // between its stacks (a splitter's handle): its edges' guides only
        }
    }
    return {nullptr, nullptr};
}

void DockArea::beginDrag(DockTabs& source, std::size_t index) {
    const Widget& tab = *source.bar_->children()[index];
    beginDrag(source, index, tab.mapToRoot({tab.size().width / 2, tab.size().height / 2}));
}

void DockArea::beginDrag(DockTabs& source, std::size_t index, Point press) {
    const Widget& tab = *source.bar_->children()[index];
    startDrag(source, {source.panelId(index)}, source.panelId(index), tab.mapFromRoot(press), true);
}

void DockArea::startDrag(DockTabs& source, std::vector<std::string> ids, std::string shown, Point titleGrab, bool tabGrab) {
    const std::size_t dragged = ids.size();
    drag_ = Drag{&source, std::move(ids), std::move(shown)};
    drag_->titleGrab = titleGrab;
    drag_->tabGrab = tabGrab;
    UiRoot* r = root();
    if (!r)
        return;
    r->captureMouse(*this);
    if (DockingHost* h = host()) {
        h->captureMouse(true);
        // all the panels of a floating window: the window goes with them, seen through so the guides under it show
        if (floating_ && panelCount() == dragged && h->placesWindows()) {
            drag_->window = r;
            drag_->grab = h->mouseOnScreen() - h->windowPosition(*r);
            h->setWindowOpacity(*r, draggedOpacity);
        }
    }
}

void DockArea::beginTitleDrag() {
    UiRoot* r = root();
    DockingHost* h = host();
    DockTabs* first = firstTabs();
    if (!r || !h || !first)
        return;
    std::vector<std::string> ids;
    forEachTabs(*node(), [&](DockTabs& tabs) {
        for (std::size_t i = 0; i < tabs.count(); ++i)
            ids.push_back(tabs.panelId(i));
    });
    if (!h->placesWindows()) {
        startDrag(*first, std::move(ids), first->panelId(first->active()), {});
        return;
    }
    drag_ = Drag{first, std::move(ids), first->panelId(first->active())};
    drag_->window = r;
    drag_->grab = h->mouseOnScreen() - h->windowPosition(*r);
    h->captureMouse(true);
    h->setWindowOpacity(*r, draggedOpacity);
}

DockTabs* DockArea::titleAt(Point point) const {
    const UiRoot* r = root();
    Widget* w = r ? r->widgetAt(mapToRoot(point)) : nullptr;
    if (!w)
        return nullptr;
    // the stack itself (by its buttons, after its tabs) on its bar, or its tab row where it has no tab
    auto* tabs = dynamic_cast<DockTabs*>(w);
    if (tabs && tabs->mapFromRoot(mapToRoot(point)).y >= tabs->barHeight())
        return nullptr;
    if (!tabs) {
        tabs = dynamic_cast<DockTabs*>(w->parent());
        if (tabs && w != tabs->bar_)
            return nullptr;
    }
    return tabs && tabs->area() == this && tabs->count() > 0 ? tabs : nullptr;
}

bool DockArea::onTitle(Point point) const {
    const DockTabs* tabs = titleAt(point);
    return tabs && tabs->title_;
}

void DockArea::onMouse(MouseEvent& event) {
    const bool left = event.button == platform::MouseButton::Left;
    if (drag_) {
        // the area has the mouse while a tab of it, or its title, is dragged
        if (event.type == MouseEventType::Move)
            dragTo(mapToRoot(event.position));
        else if (event.type == MouseEventType::Release && left)
            endDrag(mapToRoot(event.position), true);
        event.handled = true;
        return;
    }
    // a title: a floating window's (pressed twice, the window is maximized or restored; dragged, it moves and docks), or a
    // stack's (dragged, its group of panels floats and docks)
    switch (event.type) {
    case MouseEventType::Press: {
        DockTabs* tabs = left ? titleAt(event.position) : nullptr;
        if (!tabs || tabs == center_)
            return;         // (a center stack's bar: its documents are not floated as one)
        const bool window = floating_ && tabs->title_;
        if (window && !placesWindows() &&
            (!host() || !host()->supportsSystemDrag() ||
             (event.modifiers & platform::KeyModifiers::Shift) == platform::KeyModifiers::None))
            return;     // the compositor moves the window; Shift drags its whole group for docking
        event.handled = true;
        if (window && event.clicks == 2) {
            if (!maximizable()) { event.handled = true; return; }
            if (UiHost* h = root() ? root()->host() : nullptr)
                h->toggleMaximizeWindow();
            return;
        }
        titlePress_ = mapToRoot(event.position);
        pressedStack_ = window ? nullptr : tabs;
        break;
    }
    case MouseEventType::Move:
        if (!titlePress_)
            return;
        event.handled = true;
        if (const Point moved = mapToRoot(event.position) - *titlePress_; std::hypot(moved.x, moved.y) > dragThreshold) {
            const Point press = *std::exchange(titlePress_, std::nullopt);
            if (DockTabs* stack = std::exchange(pressedStack_, nullptr)) {
                std::vector<std::string> ids;
                for (std::size_t i = 0; i < stack->count(); ++i)
                    ids.push_back(stack->panelId(i));
                startDrag(*stack, std::move(ids), stack->panelId(stack->active()), stack->mapFromRoot(press));
            } else {
                beginTitleDrag();
            }
            dragTo(mapToRoot(event.position));
        }
        break;
    case MouseEventType::Release:
        if (titlePress_ && left) {
            titlePress_.reset();
            pressedStack_ = nullptr;
            event.handled = true;
        }
        break;
    case MouseEventType::Wheel:
        break;
    }
}

Size DockArea::floatingSize(const DockTabs& source) const {
    const Size size = source.size();
    const float inset = source.context() ? source.context()->theme.frame.contentInset : 0;
    const float bar = std::max(0.0f, source.style().tabHeight - source.barHeight());
    return {(size.width > 0 ? size.width : 240) + 2 * inset,
            (size.height > 0 ? size.height : 160) + 2 * inset + bar};
}

std::pair<Point, Size> DockArea::floatPlace(const Drag& drag, Point point) const {
    const UiRoot* r = root();
    const DockingHost* h = host();
    if (!r || !h)
        return {};
    Point anchor = drag.titleGrab;
    const DockTabs& source = *drag.source;
    if (drag.tabGrab) {
        const Widget& tab = *source.bar_->children()[*source.indexOf(drag.shown)];
        anchor = source.mapFromRoot(tab.mapToRoot(anchor));
    }
    const Point grabbed = h->toScreen(*r, anchor) - h->toScreen(*r, {});
    return {h->toScreen(*r, point) - grabbed, floatingSize(source)};
}

void DockArea::clearDrop() {
    if (indicator_ || guides_) {
        indicator_.reset();
        guides_.reset();
        invalidatePaint();
    }
}

void DockArea::tearOff(Point point) {
    UiRoot* r = root();
    DockingHost* h = host();
    if (!r || !h)
        return;
    drag_->tearing = true;
    const auto [position, size] = floatPlace(*drag_, point);
    r->defer([this, h, position, size] {
        if (!drag_)
            return;
        drag_->tearing = false;
        // shown without the focus: the window dragged from keeps it, and with it the mouse
        DockArea* floated = floatPanels(drag_->ids, drag_->shown, position, size, false);
        if (!floated || !floated->root()) {
            drag_.reset();
            h->captureMouse(false);
            return;
        }
        auto& stack = *floated->tabsOf(drag_->shown);
        auto& window = *floated->root();
        drag_->source = &stack;
        drag_->window = &window;
        window.layout();
        const Widget& anchor = drag_->tabGrab ? *stack.bar_->children()[stack.active()] : static_cast<Widget&>(stack);
        const Size bounds = anchor.size();
        const float height = drag_->tabGrab ? bounds.height : stack.barHeight();
        const Point local{std::clamp(drag_->titleGrab.x, 0.0f, std::max(0.0f, bounds.width - 1)),
                          std::clamp(drag_->titleGrab.y, 0.0f, std::max(0.0f, height - 1))};
        drag_->grab = h->toScreen(window, anchor.mapToRoot(local)) - h->toScreen(window, {});
        h->moveWindow(window, h->mouseOnScreen() - drag_->grab);
        h->setWindowOpacity(window, draggedOpacity);
    });
}

bool DockArea::startSystemDrag() {
    DockingHost* h = host();
    UiRoot* r = root();
    if (!h || !r || h->placesWindows())
        return false;
    if (!h->startSystemDrag(*r, {.moved = [this](const UiRoot* over, Point at) { systemDragMoved(over, at); },
                                 .ended = [this](const UiRoot* over, Point at) { systemDragEnded(over, at); }}))
        return false;
    drag_->system = true;
    return true;
}

void DockArea::dragTo(Point point, bool allowSystemDrag) {
    if (!drag_ || drag_->tearing || drag_->system)
        return;
    drag_->target = nullptr;
    drag_->share = 0.5f;
    drag_->extent = 0;
    DockArea* shown = std::exchange(drag_->shownArea, nullptr);
    UiRoot* r = root();
    if (!r)
        return;
    if (fixedStack(drag_->source)) {
        // a document of a fixed center: put among the others where it is along the bar, nowhere else
        reorderTo(point);
        if (shown)
            shown->clearDrop();
        return;
    }
    // the window and the point the mouse is over
    DockingHost* h = host();
    const UiRoot* over = r;
    Point at = point;
    // Start a compositor drag while the press is still in the floating window.
    if (allowSystemDrag && floating_ && panelCount() == drag_->ids.size() && startSystemDrag()) {
        if (shown) shown->clearDrop();
        return;
    }
    if (h && drag_->window) {
        // a window following the mouse: what is under it
        const Point mouse = h->mouseOnScreen();
        h->moveWindow(*drag_->window, mouse - drag_->grab);
        const DockingHost::Hit hit = h->windowAt(mouse, drag_->window);
        over = hit.root;
        at = hit.point;
    } else if (h && h->placesWindows()) {
        // a tab along its stack's tab bar stays there, put among the others where it is; out of it, it floats now
        if (!reorderTo(point)) {
            if (shown)
                shown->clearDrop();
            tearOff(point);
        }
        return;
    } else if (reorderTo(point)) {
        if (shown)
            shown->clearDrop();
        return;
    }
    // in its window only: out of it, it would float in a window the system places; or, where the system carries drags
    // between windows (Wayland), the system's from then on, to another window of the application
    drag_->outOfWindow = !Rect{0, 0, r->size().width, r->size().height}.contains(point);
    if (allowSystemDrag && drag_->outOfWindow && startSystemDrag()) {
        if (shown) shown->clearDrop();
        return;
    }
    showDrop(over, at, shown);
}

std::optional<Rect> DockArea::vacantRoom() const {
    if (center_) return std::nullopt;
    Rect room{0, 0, size().width, size().height};
    const auto* tree = node();
    if (!tree) return room;
    bool toolsOnly = true;
    forEachTabs(*const_cast<Widget*>(tree), [&](const DockTabs& tabs) { toolsOnly = toolsOnly && tabs.toolbarOnly(); });
    if (!toolsOnly) return std::nullopt;
    forEachTabs(*const_cast<Widget*>(tree), [&](const DockTabs& tabs) {
        const auto at = mapFromRoot(tabs.mapToRoot({}));
        const Rect occupied{at.x, at.y, tabs.size().width, tabs.size().height};
        if (occupied.right() <= room.x || occupied.x >= room.right() || occupied.bottom() <= room.y || occupied.y >= room.bottom()) return;
        const Rect pieces[]{
            {room.x, room.y, room.width, std::max(0.0f, occupied.y - room.y)},
            {room.x, occupied.bottom(), room.width, std::max(0.0f, room.bottom() - occupied.bottom())},
            {room.x, room.y, std::max(0.0f, occupied.x - room.x), room.height},
            {occupied.right(), room.y, std::max(0.0f, room.right() - occupied.right()), room.height}
        };
        room = *std::max_element(std::begin(pieces), std::end(pieces), [](Rect a, Rect b) { return a.width * a.height < b.width * b.height; });
    });
    return room.width >= 32 && room.height >= 32 ? std::optional<Rect>(room) : std::nullopt;
}

Rect DockArea::sideDrop(Widget& target, DockSide side, Rect bounds) {
    const bool horizontal = splitsHorizontally(side);
    const float thickness = target.root() ? target.root()->context().theme.dock.splitter.thickness : 0;
    const float room = std::max(1.0f, (horizontal ? bounds.width : bounds.height) - thickness);
    const auto& source = *drag_->source;
    const float wanted = along(source.size(), horizontal);
    const float half = room / 2;
    const float minimum = std::min(room, along(source.minimumLayoutSize(), horizontal));
    const float remaining = room - along(target.minimumLayoutSize(), horizontal);
    const float span = std::clamp(wanted, minimum, std::max(minimum, std::min(half, remaining)));
    drag_->share = span / room;
    // Keep an equal split proportional if removing the source changes the available room.
    drag_->extent = wanted < half && !source.toolbarOnly() ? span : 0;
    const bool far = horizontal ? (side == DockSide::End) != target.rightToLeft() : side == DockSide::Bottom;
    return horizontal ? Rect{far ? bounds.right() - span : bounds.x, bounds.y, span, bounds.height}
                      : Rect{bounds.x, far ? bounds.bottom() - span : bounds.y, bounds.width, span};
}

void DockArea::showDrop(const UiRoot* over, Point at, DockArea* shown) {
    auto [node, area] = over ? nodeAt(*over, at) : std::pair<Widget*, DockArea*>{};
    if (shown && shown != area)
        shown->clearDrop();
    if (!area)
        return;
    // an area (of no center) with nothing but what is dragged, its own window over (a floating one, where the system
    // carries the drag and the window stays): nowhere they could go in it
    if (!drag_->window && !area->center_ && drag_->source && drag_->source->area() == area && area->panelCount() <= drag_->ids.size()) {
        if (shown == area)
            area->clearDrop();
        return;
    }

    const auto vacant = area->vacantRoom();
    const auto inArea = area->mapFromRoot(at);
    const auto edges = {DockSide::Start, DockSide::End, DockSide::Top, DockSide::Bottom};
    const bool onEdge = area->node() && std::any_of(edges.begin(), edges.end(), [&](DockSide side) {
        return edgeGuide(area->size(), area->rightToLeft(), side).contains(inArea);
    });
    if (vacant && !onEdge && (!node || !area->node()) && vacant->contains(inArea)) {
        const auto local = area->mapFromRoot(at);
        const bool center = guideIn(*vacant, area->rightToLeft(), DockSide::Center).contains(local);
        area->guides_.emplace();
        area->guides_->node = area;
        area->guides_->vacant = vacant;
        area->guides_->center = true;
        area->guides_->hovered = center ? std::optional<DockSide>(DockSide::Center) : std::nullopt;
        area->indicator_ = center ? vacant : std::nullopt;
        drag_->target = center ? area : nullptr;
        drag_->side = DockSide::Center;
        drag_->shownArea = area;
        area->invalidatePaint();
        return;
    }

    // the guides at the area's edges: on one, along that edge of all of it (on a stack's tabs: into the stack, first)
    if (area->node()) {
        const bool areaRtl = area->rightToLeft();
        for (DockSide s : {DockSide::Start, DockSide::End, DockSide::Top, DockSide::Bottom}) {
            if (!edgeGuide(area->size(), areaRtl, s).contains(inArea))
                continue;
            area->guides_.emplace();
            area->guides_->node = node;
            area->guides_->center = false;
            area->guides_->edge = s;
            drag_->target = area->node();
            drag_->side = s;
            const auto bounds = area->transformToRoot().map(Rect{0, 0, area->size().width, area->size().height});
            const Rect zone = sideDrop(*drag_->target, s, bounds);
            const Point offset = area->mapFromRoot({zone.x, zone.y});
            area->indicator_ = Rect{offset.x, offset.y, zone.width, zone.height};
            area->invalidatePaint();
            drag_->shownArea = area;
            return;
        }
    }

    // the guides of the stack (or of the center); on one of them (or on the stack's tabs), where the tab would go
    auto* tabs = dynamic_cast<DockTabs*>(node);
    if (tabs && tabs->toolbarOnly()) node = nullptr;
    const bool own = tabs && tabs == drag_->source && !drag_->window;
    if (own && tabs->count() <= drag_->ids.size())
        node = nullptr;         // all its tabs dragged: nothing they could do there
    if (!node) {
        // the edges' guides only
        area->guides_.emplace();
        area->indicator_.reset();
        area->invalidatePaint();
        drag_->shownArea = area;
        return;
    }
    const Point local = node->mapFromRoot(at);
    const float bar = tabs ? tabs->barHeight() : 0.0f;
    std::optional<DockSide> side;
    if (tabs && local.y >= 0 && local.y < bar && local.x >= 0 && local.x < tabs->size().width)
        side = DockSide::Center;
    // a center takes a tab on its sides only; a fixed center's stack takes none in it
    const bool middle = tabs && !own && !area->fixedStack(tabs) && !tabs->toolbarOnly() && !(drag_->source && drag_->source->toolbarOnly());
    for (DockSide s : {DockSide::Center, DockSide::Start, DockSide::End, DockSide::Top, DockSide::Bottom}) {
        if ((s != DockSide::Center || middle) && guideOf(*node, s).contains(local))
            side = s;
    }
    if (side == DockSide::Center && !middle)
        side.reset();       // where it is already (or a fixed center: beside it only)
    // made in place, member by member (a copy of the optional side: GCC sees it as maybe uninitialized)
    area->guides_.emplace();
    area->guides_->node = node;
    area->guides_->hovered = side;
    area->guides_->center = middle;
    area->indicator_.reset();
    if (side) {
        const auto bounds = node->transformToRoot().map(Rect{0, 0, node->size().width, node->size().height});
        const Rect zone = *side == DockSide::Center
            ? node->transformToRoot().map(dropRoom(*node)) : sideDrop(*node, *side, bounds);
        const Point offset = area->mapFromRoot({zone.x, zone.y});
        area->indicator_ = Rect{offset.x, offset.y, zone.width, zone.height};
        drag_->target = node;
        drag_->side = *side;
    }
    area->invalidatePaint();
    drag_->shownArea = area;
}

void DockArea::systemDragMoved(const UiRoot* over, Point at) {
    if (!drag_ || !drag_->system)
        return;
    drag_->target = nullptr;
    drag_->share = 0.5f;
    drag_->extent = 0;
    DockArea* shown = std::exchange(drag_->shownArea, nullptr);
    if (!over) {
        if (shown)
            shown->clearDrop();
        return;
    }
    showDrop(over, at, shown);
}

void DockArea::systemDragEnded(const UiRoot* over, Point at) {
    if (!drag_ || !drag_->system)
        return;
    if (over)
        systemDragMoved(over, at);
    const Drag done = *drag_;
    drag_.reset();
    if (done.shownArea)
        done.shownArea->clearDrop();
    UiRoot* r = root();
    if (r)
        r->releaseMouse();          // (the system had the mouse: its window was not told it was let go)
    if (DockingHost* h = host())
        h->captureMouse(false);
    std::function<void()> apply;
    if (done.target) {
        const auto localDrop = over && over == done.target->root() ? std::optional<Point>{at} : std::nullopt;
        apply = [this, ids = done.ids, shown = done.shown, target = done.target, side = done.side, share = done.share,
                 extent = done.extent, localDrop] {
            movePanels(ids, shown, *target, side, share, localDrop, extent);
        };
    } else if (!over && !(floating_ && panelCount() == done.ids.size())) {
        // let go out of the application's windows: a window of its own, where the system puts it (the panels of a
        // floating window have one already)
        const auto [position, size] = floatPlace(done, {});
        apply = [this, ids = done.ids, shown = done.shown, position, size] { floatPanels(ids, shown, position, size, true); };
    } else {
        return;
    }
    if (r)
        r->defer(std::move(apply));
    else
        apply();
}

void DockArea::endDrag(Point point, bool drop) {
    if (!drag_)
        return;
    if (drag_->system)
        return;             // (the system's: it ends as it tells)
    dragTo(point, false);
    const Drag done = *drag_;
    drag_.reset();
    if (done.shownArea)
        done.shownArea->clearDrop();
    UiRoot* r = root();
    DockingHost* h = host();
    if (h) {
        h->captureMouse(false);
        if (done.window)
            h->setWindowOpacity(*done.window, 1);
    }
    if (!drop)
        return;
    std::function<void()> apply;
    if (done.target) {
        std::optional<Point> localDrop;
        if (h && !h->placesWindows() && r && r == done.target->root())
            localDrop = point;
        apply = [this, ids = done.ids, shown = done.shown, target = done.target, side = done.side, share = done.share,
                 extent = done.extent, localDrop] {
            movePanels(ids, shown, *target, side, share, localDrop, extent);
        };
    } else if (h && done.window && done.window != r) {
        apply = [h, window = done.window] { h->raiseWindow(*window); };    // torn off: it has the focus now
    } else if (h && !h->placesWindows() && done.outOfWindow && !(floating_ && panelCount() == 1)) {
        // let go out of its window: a window of its own, where the system puts it (the only panel of a floating window
        // has one already)
        const auto [position, size] = floatPlace(done, point);
        apply = [this, ids = done.ids, shown = done.shown, position, size] { floatPanels(ids, shown, position, size, true); };
    } else {
        return;
    }
    if (r)
        r->defer(std::move(apply));     // the tab that was dragged goes: not while it handles the event
    else
        apply();
}

void DockArea::paintOver(PaintContext& context) {
    const DockStyle& s = context.ui.theme.dock;
    paint::Painter& p = context.painter;
    // where a drop would go: moving there from where it showed (the mouse went to another guide), faded in where there was
    // none, out when there is none any more
    const Duration fast = context.ui.theme.motion.fast;
    if (indicator_) {
        if (*indicator_ != indicatorTo_) {
            const float shown = indicatorMove_.value();
            const Rect now{indicatorFrom_.x + (indicatorTo_.x - indicatorFrom_.x) * shown, indicatorFrom_.y + (indicatorTo_.y - indicatorFrom_.y) * shown,
                           indicatorFrom_.width + (indicatorTo_.width - indicatorFrom_.width) * shown,
                           indicatorFrom_.height + (indicatorTo_.height - indicatorFrom_.height) * shown};
            indicatorFrom_ = indicatorShown_.value() > 0 ? now : *indicator_;
            indicatorTo_ = *indicator_;
            indicatorMove_.set(0);
            indicatorMove_.animateTo(scheduler(), 1, context.ui.theme.motion.normal, Easing::OutCubic);
        }
        indicatorShown_.animateTo(scheduler(), 1, fast);
    } else {
        indicatorShown_.animateTo(scheduler(), 0, fast);
    }
    if (const float alpha = indicatorShown_.value(); alpha > 0) {
        const float t = indicatorMove_.value();
        const Rect r = Rect{indicatorFrom_.x + (indicatorTo_.x - indicatorFrom_.x) * t, indicatorFrom_.y + (indicatorTo_.y - indicatorFrom_.y) * t,
                            indicatorFrom_.width + (indicatorTo_.width - indicatorFrom_.width) * t,
                            indicatorFrom_.height + (indicatorTo_.height - indicatorFrom_.height) * t}
                           .inflated(-4);
        p.fillRoundedRect(r, s.cornerRadius, withAlpha(s.dropZone, s.dropZone.a * alpha));
        p.strokeRoundedRect(r, s.cornerRadius, 1.5f, withAlpha(s.activeLine, s.activeLine.a * alpha));
    }
    if (!guides_)
        return;
    // the cross (each guide a small picture of where the tab would go, the one under the mouse lit) and the guides at the
    // area's edges (along that edge of all of it)
    const Palette& palette = context.ui.theme.palette;
    struct Shown {
        Rect rect;
        DockSide side;
        bool lit;
        bool rtl;
    };
    std::vector<Shown> shownGuides;
    const bool empty = !node() && !center_;
    for (DockSide side : {DockSide::Start, DockSide::End, DockSide::Top, DockSide::Bottom})
        if (!empty) shownGuides.push_back({edgeGuide(size(), rightToLeft(), side), side, guides_->edge == side, rightToLeft()});
    if (guides_->vacant) {
        shownGuides.push_back({guideIn(*guides_->vacant, rightToLeft(), DockSide::Center), DockSide::Center,
            guides_->hovered == DockSide::Center, rightToLeft()});
    } else if (const Widget* node = guides_->node; node && !guides_->edge) {
        const Point offset = node->mapToRoot({}) - mapToRoot({});
        for (DockSide side : {DockSide::Center, DockSide::Start, DockSide::End, DockSide::Top, DockSide::Bottom}) {
            if ((side == DockSide::Center && !guides_->center) || (empty && side != DockSide::Center))
                continue;
            const Rect local = guideOf(*node, side);
            shownGuides.push_back({{local.x + offset.x, local.y + offset.y, local.width, local.height}, side, guides_->hovered == side,
                                   node->rightToLeft()});
        }
    }
    for (const Shown& shownGuide : shownGuides) {
        const Rect& g = shownGuide.rect;
        const DockSide side = shownGuide.side;
        const bool lit = shownGuide.lit;
        const bool rtl = shownGuide.rtl;
        p.fillRoundedRect(g, s.cornerRadius, lit ? s.activeLine : palette.surface);
        p.strokeRoundedRect(g, s.cornerRadius, 1, s.activeLine);
        const Color ink = lit ? palette.window : s.activeLine;
        Rect picture = g.inflated(-g.width * 0.22f);
        p.strokeRoundedRect(picture, 1, 1, ink);
        if (side == DockSide::Start || side == DockSide::End) {
            picture.width /= 2;
            if ((side == DockSide::End) != rtl)
                picture.x += picture.width;
        } else if (side == DockSide::Top || side == DockSide::Bottom) {
            picture.height /= 2;
            if (side == DockSide::Bottom)
                picture.y += picture.height;
        }
        p.fillRect(picture, ink);
    }
}

// ---- layouts ----

std::string DockArea::saveLayout() const {
    std::string out;
    if (const Widget* n = node())
        writeNode(out, *n, center_);
    else
        out = "{\"tabs\":[]}";
    if (!floating_ && group_->home == this) {
        json::Object placements;
        for (const auto& [id, place] : group_->places) {
            if (auto* tabs = tabsOf(id); tabs && !tabs->area()->floating()) continue;
            placements.emplace_back(id, json::Value{json::Object{
                {"stackmate", {place.stackmate}}, {"index", {static_cast<double>(place.index)}}, {"beside", {place.beside}},
                {"besideCenter", {place.besideCenter}}, {"side", {static_cast<double>(place.side)}}, {"share", {static_cast<double>(place.share)}},
                {"stretch", {static_cast<double>(place.stretch)}}, {"siblingDepth", {static_cast<double>(place.siblingDepth)}},
                {"tabBarHidden", {place.tabBarHidden}}
            }});
        }
        if (!placements.empty()) {
            out.pop_back();
            out += ",\"placements\":" + json::write(json::Value{std::move(placements)}) + '}';
        }
    }
    return out;
}

std::vector<std::string> DockArea::panelsIn(std::string_view layout) {
    std::vector<std::string> ids;
    std::string message;
    if (const std::optional<json::Value> saved = json::parse(layout, &message); saved && validNode(*saved, message))
        collectPanels(*saved, ids);
    return ids;
}

bool DockArea::restoreFloating(std::string_view layout, Point position, Size size, bool animated) {
    DockingHost* h = host();
    if (!h || !root())
        return false;
    // the panels it names, out of where they are, into a floating area of the group
    std::unique_ptr<DockArea> area = makeSibling(nullptr);
    area->floating_ = true;
    for (const std::string& id : panelsIn(layout)) {
        DockTabs* tabs = tabsOf(id);
        if (!tabs || tabs->area() == area.get())
            continue;
        DockArea* from = tabs->area();
        DockPanel panel = tabs->take(*tabs->indexOf(id));
        prune(*tabs);
        area->addPanel(std::move(panel));
        from->closeIfEmpty();
    }
    DockTabs* first = area->firstTabs();
    if (!first)
        return false;
    area->restoreLayout(layout);
    LocalizedText title = area->firstTabs()->panelTitle(0);
    DockArea* restored = area.get();
    DockArea* home = homeFor();
    h->openWindow({.title = std::move(title),
                   .content = std::move(area),
                   .titleCenter = nullptr,
                   .position = position,
                   .size = size,
                   .owner = home ? home->root() : root(),
                   .titleBar = false});
    if (home)
        home->showFloating(home->visibleInTree());      // hidden with its major tab, when that is not shown
    if (animated)
        forEachTabs(*restored->node(), [](DockTabs& tabs) { tabs.rise(); });
    return true;
}

bool DockArea::restoreLayout(std::string_view layout, std::string* error) {
    std::string message;
    const std::optional<json::Value> saved = json::parse(layout, &message);
    if (!saved || !validNode(*saved, message)) {
        if (error)
            *error = saved ? message : "not JSON: " + message;
        return false;
    }
    if (const auto* value = saved->member("placements"); value && value->object() && !floating_) {
        for (const auto& [id, item] : *value->object()) {
            if (!item.object()) continue;
            const auto text = [&](std::string_view name) {
                const auto* part = item.member(name);
                return part && part->string() ? *part->string() : std::string{};
            };
            const auto flag = [&](std::string_view name) {
                const auto* part = item.member(name);
                const bool* b = part ? std::get_if<bool>(&part->data) : nullptr;
                return b && *b;
            };
            DockGroup::Place place;
            place.stackmate = text("stackmate");
            place.index = static_cast<std::size_t>(std::clamp(numberOf(item.member("index"), 0), 0.0f, 65535.0f));
            place.beside = text("beside");
            place.besideCenter = flag("besideCenter");
            const float side = numberOf(item.member("side"), 0);
            if (side < 0 || side > static_cast<float>(DockSide::Bottom)) continue;
            place.side = static_cast<DockSide>(side);
            place.share = std::clamp(numberOf(item.member("share"), 0.3f), 0.05f, 0.95f);
            place.stretch = std::max(0.0f, numberOf(item.member("stretch"), 0));
            place.siblingDepth = static_cast<std::size_t>(std::clamp(numberOf(item.member("siblingDepth"), 0), 0.0f, 65535.0f));
            place.tabBarHidden = flag("tabBarHidden");
            group_->places.insert_or_assign(id, std::move(place));
        }
    }
    // every panel out, the tree made again from the layout, those it does not name in the first stack
    std::map<std::string, DockPanel> panels;
    if (Widget* n = node()) {
        std::vector<DockTabs*> stacks;
        forEachTabs(*n, [&](DockTabs& tabs) { stacks.push_back(&tabs); });
        for (DockTabs* tabs : stacks) {
            while (tabs->count() > 0) {
                DockPanel panel = tabs->take(0);
                std::string id = panel.id;
                panels.emplace(std::move(id), std::move(panel));
            }
        }
    }
    // the center out too, kept for where the layout puts it
    std::unique_ptr<Widget> center = center_ ? center_->parent()->removeChild(*center_) : nullptr;
    if (Widget* n = node())
        removeChild(*n);
    std::unique_ptr<Widget> built = buildNode(*saved, panels, center, !floating_);     // a floating window's bars are its title
    if (center) {
        // a layout without the center: the center first, the layout beside it
        center->setStretch(3);
        if (built) {
            auto split = std::make_unique<DockSplit>(Orientation::Horizontal);
            built->setStretch(1);
            split->addChild(std::move(center));
            split->addChild(std::move(built));
            built = std::move(split);
        } else {
            built = std::move(center);
        }
    }
    if (built)
        addChild(std::move(built), 0);
    // those it does not name join the first stack (not the center's), which still shows the tab the layout says
    DockTabs* first = firstSideTabs();
    const std::size_t shown = first ? first->active() : 0;
    for (auto& [id, panel] : panels)
        addPanel(std::move(panel));
    if (first && first == firstSideTabs())
        first->setActive(shown);
    if (reflow_.running()) {
        reflow_.set(1);
        reflowStepped();   // the old tree's geometry cannot animate the restored one
    }
    return true;
}

} // namespace glw
