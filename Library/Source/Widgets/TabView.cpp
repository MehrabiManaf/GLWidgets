// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/TabView.hpp>

#include "Widgets/TabPaint.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>

namespace glw {

namespace {

constexpr float dragThreshold = 6;      // dips the mouse moves with a tab before it is dragged
constexpr float wheelStep = 40;         // dips the tabs scroll by a step of the wheel
constexpr float closeRoom = 28;         // at a tab's end side, for its ×
constexpr float edge = 1;               // the stack's edge, around its page

// A tab: its title, drawn as the bar says (shown, under the mouse, pressed). The bar has the mouse for all of them.
class TabFace final : public Widget {
public:
    TabFace(const TabView& view, const LocalizedText& title, bool closable) : view_(view), closable_(closable) {
        setHitTestVisible(false);
        setClipsChildren(true);
        setPadding({10, 0, closable ? closeRoom : 10.0f, 0});
        setMinimumSize({view.style().tabMinimumWidth, 0});
        setMaximumSize({view.style().tabMaximumWidth, unbounded});
        label_ = &add(std::make_unique<Label>(Label::Props{.text = title, .elide = true}));
        label_->setAlignment(Alignment::Start, Alignment::Center);
        label_->setHitTestVisible(false);
    }

    bool active = false, hot = false, pressed = false, closeHot = false;

    const DockStyle& faceStyle() const { return active ? view_.style() : view_.inactiveTabStyle(); }

    // Its title's color, as it is now.
    void showState() {
        const DockStyle& s = faceStyle();
        label_->setColor(active || hot ? s.text : s.mutedText);
        invalidatePaint();
    }

    // Its × at the end side.
    Rect closeRect() const {
        const float y = size().height / 2 - 8;
        return rightToLeft() ? Rect{6, y, 16, 16} : Rect{size().width - 22, y, 16, 16};
    }
    bool closable() const { return closable_; }
    bool cut() const { return label_->size().width + 0.5f < label_->measure({unbounded, unbounded}).width; }

protected:
    Size measureContent(Size available) override {
        const Size text = Widget::measureContent(available);
        return {text.width, std::max(text.height, view_.style().tabHeight)};
    }
    void paint(PaintContext& context) override {
        const DockStyle& s = faceStyle();
        if (active && s.islandBevel.relief <= 0)
            tabs::paintTab(context, tabs::surfaceStyle(view_, s), size(), true, {.hovered = hot, .pressed = pressed && hot});
        else
            tabs::paintTab(context, s, size(), active, {.hovered = hot, .pressed = pressed && hot});
        if (closable_ && (hot || active))
            tabs::paintClose(context, s, closeRect(), closeHot);
    }

private:
    const TabView& view_;
    bool closable_;
    Label* label_ = nullptr;
};

} // namespace

// The tabs side by side, scrolled when they do not fit. It has the mouse for them: a press shows a tab (or on its ×, asks
// to close it), a drag moves it along. With the focus, the arrows show the tab before or after, Home and End the first and
// the last.
class TabView::Bar final : public Widget {
public:
    explicit Bar(TabView& view) : view_(view) {
        setClipsChildren(true);
        setFocusable(true);
    }

    TabFace& face(std::size_t i) const { return static_cast<TabFace&>(*children()[i]); }
    void reveal() {
        reveal_ = true;
        invalidateLayout();
    }
    // The faces made again keep what the mouse does on them.
    void restore() {
        for (std::size_t i = 0; i < children().size(); ++i) {
            TabFace& f = face(i);
            f.active = view_.current_ == i;
            f.hot = hot_ == i;
            f.pressed = pressed_ == i;
            f.showState();
        }
        invalidatePaint();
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
        widths_.clear();
        total_ = 0;
        for (const auto& tab : children()) {
            widths_.push_back(tab->measure({unbounded, content.height}).width);
            total_ += widths_.back();
        }
        if (reveal_ && view_.current_ && *view_.current_ < widths_.size()) {
            float start = 0;
            for (std::size_t i = 0; i < *view_.current_; ++i)
                start += widths_[i];
            const float end = start + widths_[*view_.current_];
            if (start < offset_)
                offset_ = start;
            else if (end > offset_ + content.width)
                offset_ = end - content.width;
        }
        reveal_ = false;
        offset_ = std::clamp(offset_, 0.0f, std::max(0.0f, total_ - content.width));
        const bool rtl = rightToLeft();
        float at = -offset_;
        for (std::size_t i = 0; i < widths_.size(); ++i) {
            const float x = rtl ? content.right() - at - widths_[i] : content.x + at;
            children()[i]->arrange({x, content.y, widths_[i], content.height});
            at += widths_[i];
        }
    }

    std::optional<ToolTip> toolTipAt(Point point) const override {
        const auto i = tabAt(point);
        if (!i)
            return std::nullopt;
        if (const auto& tip = view_.tabs_[*i].toolTip)
            return tip;
        return face(*i).cut() ? std::optional<ToolTip>(ToolTip{.text = view_.tabs_[*i].title}) : std::nullopt;
    }

    void onMouse(MouseEvent& event) override {
        switch (event.type) {
        case MouseEventType::Press: {
            const auto i = tabAt(event.position);
            if (!i)
                return;
            event.handled = true;
            if (event.button == platform::MouseButton::Middle) {
                view_.requestClose(*i);
                return;
            }
            if (event.button != platform::MouseButton::Left)
                return;
            if (face(*i).closable() && onClose(*i, event.position)) {
                pressedClose_ = *i;
                return;
            }
            view_.setCurrent(*i);
            pressed_ = dragStart_ = *i;
            pressX_ = event.position.x;
            dragging_ = false;
            restore();
            break;
        }
        case MouseEventType::Move: {
            hover(event.position);
            if (!pressed_)
                return;
            event.handled = true;
            if (!dragging_ && std::abs(event.position.x - pressX_) > dragThreshold && view_.props_.movable && view_.count() > 1)
                dragging_ = true;
            if (dragging_)
                dragTo(event.position);
            break;
        }
        case MouseEventType::Release:
            if (event.button != platform::MouseButton::Left)
                return;
            event.handled = true;
            if (const auto closing = std::exchange(pressedClose_, std::nullopt)) {
                if (tabAt(event.position) == closing && onClose(*closing, event.position))
                    view_.requestClose(*closing);
                return;
            }
            if (pressed_ && dragging_ && view_.props_.onMoved && *pressed_ != dragStart_)
                view_.props_.onMoved(*dragStart_, *pressed_);
            pressed_.reset();
            dragging_ = false;
            restore();
            break;
        case MouseEventType::Wheel: {
            const float most = std::max(0.0f, total_ - area_.width);
            if (most <= 0)
                return;
            const float step = (-event.wheelDelta.y + (rightToLeft() ? -event.wheelDelta.x : event.wheelDelta.x)) * wheelStep;
            offset_ = std::clamp(offset_ + step, 0.0f, most);
            rearrange();
            invalidatePaint();
            event.handled = true;
            break;
        }
        }
    }

    void onHoverChanged(bool hovered) override {
        if (!hovered)
            hover({-1e9f, -1e9f});
    }


    void onKey(KeyEvent& event) override {
        if (!event.pressed || event.modifiers != platform::KeyModifiers::None || view_.tabs_.empty())
            return;
        using platform::Key;
        const std::size_t last = view_.tabs_.size() - 1;
        const std::size_t at = view_.current_.value_or(0);
        // the arrows as the tabs go: mirrored right to left
        const bool rtl = rightToLeft();
        std::optional<std::size_t> to;
        switch (event.key) {
        case Key::Left: to = rtl ? std::min(at + 1, last) : (at > 0 ? at - 1 : 0); break;
        case Key::Right: to = rtl ? (at > 0 ? at - 1 : 0) : std::min(at + 1, last); break;
        case Key::Home: to = 0; break;
        case Key::End: to = last; break;
        default: return;
        }
        event.handled = true;
        view_.setCurrent(*to);
    }

private:
    std::optional<std::size_t> tabAt(Point point) const {
        for (std::size_t i = 0; i < children().size(); ++i) {
            const Rect b = children()[i]->bounds();
            if (b.contains(point) && area_.contains(point))
                return i;
        }
        return std::nullopt;
    }
    bool onClose(std::size_t i, Point point) const {
        const TabFace& f = face(i);
        const Point local{point.x - f.bounds().x, point.y - f.bounds().y};
        return f.closeRect().contains(local);
    }
    void hover(Point point) {
        const auto i = tabAt(point);
        bool changed = i != hot_;
        hot_ = i;
        for (std::size_t k = 0; k < children().size(); ++k) {
            TabFace& f = face(k);
            const bool closeHot = i == k && f.closable() && onClose(k, point);
            changed = changed || closeHot != f.closeHot;
            f.closeHot = closeHot;
            f.hot = hot_ == k;
            f.showState();
        }
        if (changed)
            invalidatePaint();
    }
    // The tab pressed goes where the mouse is: past the middle of a neighbour, it takes its place.
    void dragTo(Point point) {
        const std::size_t at = *pressed_;
        const bool rtl = rightToLeft();
        std::size_t to = 0;
        for (std::size_t i = 0; i < children().size(); ++i) {
            const float middle = children()[i]->bounds().center().x;
            if (i != at && (rtl ? point.x < middle : point.x > middle))
                ++to;       // the mouse is past it: the tab goes after it
        }
        if (to == at)
            return;
        pressed_ = to;
        view_.moveTab(at, to);      // the faces made again (the bar keeps the mouse)
    }

    TabView& view_;
    Rect area_;
    std::vector<float> widths_;
    float total_ = 0;
    float offset_ = 0;
    bool reveal_ = false;
    std::optional<std::size_t> hot_, pressed_, pressedClose_, dragStart_;
    float pressX_ = 0;
    bool dragging_ = false;
};

TabView::TabView() : TabView(Props{}) {}

TabView::TabView(Props props) : props_(std::move(props)) {
    bar_ = &add(std::make_unique<Bar>(*this));
}

TabView::~TabView() = default;

const DockStyle& TabView::style() const {
    if (const UiContext* ui = context())
        return ui->theme.dock;
    static const DockStyle unstyled = Theme::dark().dock;
    return unstyled;
}

std::size_t TabView::addTab(LocalizedText title, std::unique_ptr<Widget> content) {
    insertTab(tabs_.size(), std::move(title), std::move(content));
    return tabs_.size() - 1;
}

void TabView::insertTab(std::size_t index, LocalizedText title, std::unique_ptr<Widget> content) {
    index = std::min(index, tabs_.size());
    Widget& page = add(std::move(content));
    tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(index), Tab{std::move(title), &page, std::nullopt});
    if (current_ && *current_ >= index)
        ++*current_;
    current(index, true);
}

std::unique_ptr<Widget> TabView::removeTab(std::size_t index) {
    if (index >= tabs_.size())
        return nullptr;
    Widget* page = tabs_[index].content;
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
    std::unique_ptr<Widget> taken = removeChild(*page);
    taken->setVisible(true);
    // the one shown stays; if it went, the one in its place (or before it, at the end)
    const std::optional<std::size_t> old = current_;
    std::optional<std::size_t> next;
    if (!tabs_.empty() && old)
        next = *old > index ? *old - 1 : *old == index ? std::min(index, tabs_.size() - 1) : *old;
    current(next, next != old || old == index);
    return taken;
}

void TabView::moveTab(std::size_t from, std::size_t to) {
    if (from >= tabs_.size() || to >= tabs_.size() || from == to)
        return;
    Tab tab = std::move(tabs_[from]);
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(from));
    tabs_.insert(tabs_.begin() + static_cast<std::ptrdiff_t>(to), std::move(tab));
    std::optional<std::size_t> shown = current_;
    if (shown) {
        if (*shown == from)
            shown = to;
        else if (from < *shown && to >= *shown)
            --*shown;
        else if (from > *shown && to <= *shown)
            ++*shown;
    }
    const bool changed = shown != current_;
    current_ = shown;
    rebuild();
    if (changed && props_.onCurrentChanged)
        props_.onCurrentChanged(current_);
}

void TabView::step(int by) {
    if (tabs_.empty())
        return;
    const auto n = static_cast<std::ptrdiff_t>(tabs_.size());
    const auto at = static_cast<std::ptrdiff_t>(current_.value_or(0));
    setCurrent(static_cast<std::size_t>(((at + by) % n + n) % n));
}

void TabView::setTabBarVisible(bool visible) {
    bar_->setVisible(visible);
}

bool TabView::tabBarVisible() const { return bar_->visible(); }

void TabView::onPreviewKey(KeyEvent& event) {
    if (!tabBarVisible()) return;
    // Ctrl+Tab and Ctrl+Page Down: the next tab (from the last, the first); with Shift, or Page Up, the one before
    using platform::Key;
    using platform::KeyModifiers;
    if (!event.pressed)
        return;
    const KeyModifiers m = event.modifiers;
    if (event.key == Key::Tab && (m == KeyModifiers::Control || m == (KeyModifiers::Control | KeyModifiers::Shift)))
        step(m == KeyModifiers::Control ? 1 : -1);
    else if (m == KeyModifiers::Control && (event.key == Key::PageDown || event.key == Key::PageUp))
        step(event.key == Key::PageDown ? 1 : -1);
    else
        return;
    event.handled = true;
}

void TabView::setCurrent(std::size_t index) {
    if (index < tabs_.size() && current_ != index)
        current(index, true);
}

void TabView::current(std::optional<std::size_t> index, bool tell) {
    current_ = index;
    for (std::size_t i = 0; i < tabs_.size(); ++i)
        tabs_[i].content->setVisible(index == i);
    rebuild();
    bar_->reveal();
    if (tell && props_.onCurrentChanged)
        props_.onCurrentChanged(current_);
}

void TabView::setTitle(std::size_t index, LocalizedText title) {
    if (index >= tabs_.size())
        return;
    tabs_[index].title = std::move(title);
    rebuild();
}

void TabView::setTabToolTip(std::size_t index, ToolTip tip) {
    if (index < tabs_.size())
        tabs_[index].toolTip = tip.empty() ? std::nullopt : std::optional<ToolTip>(std::move(tip));
}

std::optional<std::size_t> TabView::indexOf(const Widget& content) const {
    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].content == &content)
            return i;
    }
    return std::nullopt;
}

void TabView::setClosable(bool closable) {
    props_.closable = closable;
    rebuild();
}

void TabView::rebuild() {
    while (!bar_->children().empty())
        bar_->removeChild(*bar_->children().back());
    for (const Tab& tab : tabs_)
        bar_->add(std::make_unique<TabFace>(*this, tab.title, props_.closable));
    bar_->restore();
    invalidateLayout();
}

void TabView::requestClose(std::size_t index) {
    const auto close = [this, index] {
        if (index >= tabs_.size())
            return;
        if (props_.onCloseRequested)
            props_.onCloseRequested(index);
        else
            removeTab(index);
    };
    if (UiRoot* r = root())
        r->defer(close);
    else
        close();
}

Rect TabView::tabRect(std::size_t index) const {
    if (!tabBarVisible() || index >= bar_->children().size())
        return {};
    const Rect b = bar_->children()[index]->bounds();
    const Rect bar = bar_->bounds();
    return {bar.x + b.x, bar.y + b.y, b.width, b.height};
}

void TabView::onStyleChanged() {
    rebuild();      // the tabs' widths are the style's
}

Size TabView::measureContent(Size available) {
    const float bar = tabBarVisible() ? style().tabHeight : 0;
    bar_->measure({available.width, bar});
    // as big as its biggest page: the same whichever is shown
    Size page;
    const Size room{std::max(0.0f, available.width - 2 * edge), std::max(0.0f, available.height - bar - edge)};
    for (const Tab& tab : tabs_) {
        const Insets m = tab.content->margin();
        const Size s = tab.content->measureEvenHidden(room);
        page.width = std::max(page.width, s.width + m.horizontal());
        page.height = std::max(page.height, s.height + m.vertical());
    }
    return {page.width + 2 * edge, bar + page.height + edge};
}

void TabView::arrangeContent(const Rect& content) {
    const float bar = tabBarVisible() ? style().tabHeight : 0;
    const bool rtl = rightToLeft();
    const float lead = tabs::leadingInset(style(), content.width);
    bar_->arrange({content.x + (rtl ? 0 : lead), content.y, content.width - lead, bar});
    const Rect below{content.x + edge, content.y + bar, std::max(0.0f, content.width - 2 * edge),
                     std::max(0.0f, content.height - bar - edge)};
    if (current_)
        arrangeInCell(*tabs_[*current_].content, below, rtl);
}

void TabView::paint(PaintContext& context) {
    if (!tabBarVisible()) return;
    std::optional<Rect> active;
    if (current_)
        active = tabRect(*current_);
    tabs::paintStack(context, tabs::surfaceStyle(*this, style()), size(), style().tabHeight, active, bar_->bounds());
}

} // namespace glw
