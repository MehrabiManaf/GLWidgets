// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <GLWidgets/Core/Assert.hpp>
#include "DockMotion.hpp"
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>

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
    // Application shutdown can destroy popup roots before their owners,
    // without sending the normal windowClosing notification.
    ~ToolTipView() override { onWindowClosing(); }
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
    // A composite's destructor can remove a child after a sibling has already been
    // destroyed. forget() must not walk stale paths or call handlers during teardown.
    tipFor_ = focus_ = capture_ = dropTarget_ = nullptr;
    buttonsDown_ = 0;
    hovered_.clear();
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
    // Passive labels and delegate cells leave clicks to their parent. Check them only
    // when no interactive widget already provides a more specific tip.
    if (!with && !hovered_.empty()) {
        Widget* parent = hovered_.back();
        if (!parent->children_.empty()) {
            const Point local = parent->mapFromRoot(mouse_);
            Widget* child = hit(*parent, {local.x + parent->bounds_.x, local.y + parent->bounds_.y}, true);
            for (; child && child != parent; child = child->parent_) {
                auto tip = child->toolTipAt(child->mapFromRoot(mouse_));
                if (tip && !tip->empty()) {
                    text = std::move(tip);
                    with = child;
                    break;
                }
            }
        }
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

void UiRoot::setContentShift(Point shift) {
    if (shift == contentShift_)
        return;
    contentShift_ = shift;
    // placed again where it is (its measure is kept)
    needsLayout_ = true;
    needsPaint_ = true;
}

struct UiRoot::MotionPass {
    const Arrival& motion;
    Rect panel;
    const Widget* page = nullptr;
    std::vector<PaintItem>* deferred = nullptr;
    bool carryCharts = false;
    const LandingPlane* source = nullptr;
};

namespace {

constexpr Rect foregroundBounds{-1e6f, -1e6f, 2e6f, 2e6f};

} // namespace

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
            std::stable_sort(later.begin(), later.end(), [](const Later& a, const Later& b) { return a.motion.sequence < b.motion.sequence; });
            // Keep a batch boundary even when foreground and background share a texture.
            list.foregroundStart = painter.mark().commands;
        }
        for (const Later& item : later)
            paintForeground(item, context);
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

void UiRoot::paintForeground(const Later& later, PaintContext& context) {
    paint::Painter& painter = context.painter;
    Widget& widget = *later.item.widget;
    const Arrival& motion = later.motion;
    if (motion.opacity <= 0) return;
    const Rect bounds = later.item.transform.map(widget.bounds_);
    const auto paintPart = [&](const PaintItem& item, const MotionPass* pass = nullptr) {
        painter.pushTransform(item.transform);
        if (item.clip) painter.pushClip(item.transform.unmap(*item.clip));
        paintTree(*item.widget, context, item.visible, nullptr, pass);
        if (item.clip) painter.popClip();
        painter.popTransform();
    };

    if (const auto& stages = motion.stages) {
        std::vector<PaintItem> deferred;
        if (stages->page != &widget) {
            auto mark = painter.mark();
            mark.coverProjectedClip = true;
            // The stack leads. Defer its tab and page to their own overlapping phases.
            MotionPass frame{motion, bounds, stages->page, &deferred};
            paintPart(later.item, &frame);
            paintDockFrame(painter, mark, motion, bounds);
        } else {
            deferred.push_back(later.item);
        }
        Arrival page = motion;
        page.progress = stages->pageProgress;
        std::optional<LandingPlane> source;
        if (stages->pageProgress > 0 && stages->sourceWindow) source.emplace(painter, *stages->sourceWindow);
        const LandingPlane* plane = source ? &*source : nullptr;
        for (const PaintItem& part : deferred) {
            const Rect box = part.transform.map(part.widget->bounds_);
            if (part.widget == stages->tab) {
                if (const auto tab = part.widget->arrival(); tab && tab->opacity > 0) {
                    auto mark = painter.mark();
                    mark.coverProjectedClip = true;
                    paintPart(part);
                    paintArriving(painter, mark, *tab, box);
                }
                continue;
            }
            if (stages->pageProgress <= 0) continue;
            if (page.usesControlMotion()) {
                MotionPass pieces{.motion = page, .panel = box, .source = plane};
                paintPart(part, &pieces);
            } else {
                auto mark = painter.mark();
                mark.coverProjectedClip = true;
                paintPart(part);
                placeDockPage(painter, mark, *part.widget, page, box, plane);
            }
        }
        return;
    }

    std::vector<PaintItem> charts;
    MotionPass rising{motion, bounds, nullptr, &charts, motion.carryCharts};
    auto mark = painter.mark();
    // A floating panel moves as a surface. A tighter approximation would cut
    // off the near edges of its title and its first rows during a turn.
    mark.coverProjectedClip = motion.floatingPanel || motion.dockTab;
    paintPart(later.item, &rising);
    if (!motion.usesControlMotion()) paintArriving(painter, mark, motion, bounds);
    for (const PaintItem& chart : charts) {
        const auto chartMark = painter.mark();
        paintPart(chart);
        placeRisingChart(painter, chartMark, motion.progress, chart.transform.map(chart.widget->bounds_),
                         context.ui.theme.reliefBricks.has_value());
    }
}

void UiRoot::paintTree(Widget& widget, PaintContext& inherited, const Rect& visible, std::vector<Later>* later,
                       const MotionPass* pass) {
    // Leave room for the parts that paint outside their bounds, such as a focus ring or a shadow.
    constexpr float overhang = 24;
    if ((!widget.visible_ && !(widget.parent_ && widget.parent_->paintsHiddenChild(widget))) ||
        !widget.bounds_.inflated(overhang).intersects(visible))
        return;
    PaintContext context{inherited.painter, widget.ui_ ? *widget.ui_ : inherited.ui};
    paint::Painter& painter = context.painter;
    if (later) {
        auto arrival = widget.parent_ ? widget.parent_->childArrival(widget) : std::nullopt;
        if (!arrival) arrival = widget.arrival();
        if (arrival) {
            later->push_back({{&widget, painter.transform(), {}, foregroundBounds}, *arrival});
            return;
        }
    }
    if (pass && pass->deferred &&
        (pass->page == &widget ||
         (pass->page && pass->motion.stages->tab == &widget) ||
         (pass->carryCharts && isChart(widget)))) {
        pass->deferred->push_back({&widget, painter.transform(), painter.clip(), visible});
        return;
    }

    // Deferred animations may start inside a themed subtree.
    const bool scoped = &context.ui != &inherited.ui;
    if (scoped) {
        painter.setReliefBricks(context.ui.theme.reliefBricks);
        painter.setGlassReliefs(context.ui.theme.glassReliefs);
    }
    // Labels stay on their controls. Charts own their piece motion, and the
    // rows and headers of an item viewport move together as one readable surface.
    const Arrival* controls = pass && !pass->page && pass->motion.usesControlMotion() ? &pass->motion : nullptr;
    const bool chart = controls && controls->stages && isChart(widget);
    const bool viewport = controls && isItemViewport(widget);
    const bool onePiece = controls && (chart || viewport || std::all_of(widget.children_.begin(), widget.children_.end(), [](const auto& child) {
        return dynamic_cast<const Label*>(child.get()) != nullptr;
    }));
    const Rect box = controls ? painter.transform().map(widget.bounds_) : Rect{};
    auto mark = controls ? painter.mark() : paint::Painter::Mark{};
    mark.coverProjectedClip = controls && controls->stages;
    painter.pushTransform({1, {widget.bounds_.x, widget.bounds_.y}});
    widget.paint(context);
    if (controls && !onePiece)
        placeControl(painter, mark, widget, *controls, box, pass->panel, pass->source);
    Rect inside{visible.x - widget.bounds_.x, visible.y - widget.bounds_.y, visible.width, visible.height};
    if (widget.clipsChildren_) {
        painter.pushClip(widget.childrenClip());
        inside = inside.intersected(widget.childrenClip());
    }
    const paint::Transform transform = widget.childrenTransform();
    const bool transformed = !transform.identity();
    if (transformed) {
        painter.pushTransform(transform);
        inside = transform.unmap(inside);
    }
    for (const auto& child : widget.children_) {
        const bool painting = child->visible_ || widget.paintsHiddenChild(*child);
        const auto lifted = painting ? widget.childLifted(*child) : std::nullopt;
        const paint::Painter::Mark childMark = lifted ? painter.mark() : paint::Painter::Mark{};
        if (const std::optional<Rect> cut = widget.childClip(*child)) {
            painter.pushClip(*cut);
            paintTree(*child, context, inside.intersected(*cut), later, onePiece ? nullptr : pass);
            painter.popClip();
        } else {
            paintTree(*child, context, inside, later, onePiece ? nullptr : pass);
        }
        if (lifted)
            painter.place(childMark, painter.transform().map(child->bounds_.center()), *lifted);
    }
    if (transformed)
        painter.popTransform();
    if (widget.clipsChildren_)
        painter.popClip();
    auto overlay = controls && !onePiece ? painter.mark() : mark;
    overlay.coverProjectedClip = mark.coverProjectedClip;
    widget.paintOver(context);
    painter.popTransform();
    if (viewport && controls->fromBehind)
        placeRisingChart(painter, overlay, controls->progress, box, context.ui.theme.reliefBricks.has_value());
    else if (chart || viewport)
        placeDockPage(painter, overlay, widget, *controls, box, pass->source);
    else if (controls)
        placeControl(painter, overlay, widget, *controls, box, pass->panel, pass->source);
    if (scoped) {
        painter.setReliefBricks(inherited.ui.theme.reliefBricks);
        painter.setGlassReliefs(inherited.ui.theme.glassReliefs);
    }
}

// ---- finding widgets ----

Widget* UiRoot::hit(Widget& widget, Point point, bool includePassive) {
    if (!widget.visible_ || !widget.bounds_.contains(point))
        return nullptr;
    const Point local{point.x - widget.bounds_.x, point.y - widget.bounds_.y};
    // the last child is painted last, over the others: it is asked first; none where they are cut away
    if (!widget.clipsChildren_ || widget.childrenClip().contains(local)) {
        const Point inner = widget.childrenTransform().unmap(local);
        for (auto it = widget.children_.rbegin(); it != widget.children_.rend(); ++it) {
            if (const std::optional<Rect> cut = widget.childClip(**it); cut && !cut->contains(inner))
                continue;
            if (Widget* found = hit(**it, inner, includePassive))
                return found;
        }
    }
    return (includePassive || widget.hitTestVisible_) ? &widget : nullptr;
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
                                   if (!key.handled && action->visible() && action->enabled() && action->shortcut().matches(e.key, e.modifiers)) {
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
        // A press handler may have released the mouse while opening a dialog.
        if (Widget* handler = route(target, event, e.position); handler && buttonsDown_ > 0)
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
