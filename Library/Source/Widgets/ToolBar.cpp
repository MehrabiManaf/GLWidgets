// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/ToolBar.hpp>
#include "IconContrast.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Menu.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <array>

namespace glw {

namespace {

constexpr float separatorWidth = 9;
constexpr float parkedAt = -100000;     // where what does not fit waits: out of sight, out of the mouse's way
constexpr float textGap = 6;            // between a button's icon and its text

const ToolBarStyle& toolStyle(const Widget& widget) {
    if (const UiRoot* r = widget.root())
        return r->context().theme.toolBar;
    static const ToolBarStyle unstyled = Theme::dark().toolBar;
    return unstyled;
}

// Buttons share a handful of ink/background pairs across their normal, hovered, pressed and checked states.
Color toolIconInk(Color ink, Color surface) {
    struct Entry { Color ink, surface, adjusted; };
    static thread_local std::array<Entry, 8> entries;
    static thread_local std::size_t used = 0, next = 0;
    for (std::size_t i = 0; i < used; ++i)
        if (entries[i].ink == ink && entries[i].surface == surface) return entries[i].adjusted;
    const Color adjusted = iconInk(ink, relativeLuminance(surface));
    entries[next] = {ink, surface, adjusted};
    next = (next + 1) % entries.size();
    used = std::min(used + 1, entries.size());
    return adjusted;
}

// Three dots: what does not fit.
Icon moreIcon() {
    return Icon::fromPainter([](paint::Painter& p, const Rect& r, Color color) {
        const Point c = r.center();
        for (int i = -1; i <= 1; ++i)
            p.fillCircle({c.x + static_cast<float>(i) * r.width * 0.3f, c.y}, r.width * 0.09f, color);
    });
}

} // namespace

// ---- a button ----

ToolButton::ToolButton(std::shared_ptr<Action> action, bool showText) : action_(std::move(action)), showText_(showText) {
    if (showText_ || action_->icon().empty()) {
        label_ = &add(std::make_unique<Label>());
        label_->setHitTestVisible(false);
        label_->setAlignment(Alignment::Start, Alignment::Center);
    }
    observing_ = action_->observe([this] { update(); });
    update();
}

ToolButton::~ToolButton() {
    action_->unobserve(observing_);
}

const ToolBarStyle& ToolButton::style() const {
    return toolStyle(*this);
}

void ToolButton::update() {
    // its text and tooltip: the action's, translated, without the mnemonic's &; its shortcut said in the tooltip
    const std::string text = withoutMnemonic(context() ? translate(action_->text()) : action_->text().source);
    if (label_)
        label_->setText(LocalizedText(text));
    if (!action_->toolTip().source.empty()) {
        setToolTip(action_->toolTip());
    } else {
        const std::string shortcut = action_->shortcut().text();
        setToolTip(LocalizedText(shortcut.empty() ? text : text + " (" + shortcut + ")"));
    }
    setEnabled(action_->enabled());
    invalidateLayout();
}

void ToolButton::setSizes(std::optional<float> buttonSize, std::optional<float> iconSize) {
    if (buttonSize == buttonSize_ && iconSize == iconSize_)
        return;
    buttonSize_ = buttonSize;
    iconSize_ = iconSize;
    invalidateLayout();
}

Size ToolButton::measureContent(Size) {
    const float button = buttonSize(), iconSide = iconSize();
    if (!label_)
        return {button, button};
    const Size text = label_->measure({unbounded, unbounded});
    const float icon = action_->icon().empty() ? 0.0f : iconSide + textGap;
    return {std::max(button, (button - iconSide) / 2 * 2 + icon + text.width), button};
}

void ToolButton::arrangeContent(const Rect& content) {
    if (!label_)
        return;
    const float button = buttonSize(), iconSide = iconSize();
    const float start = (button - iconSide) / 2 + (action_->icon().empty() ? 0.0f : iconSide + textGap);
    const float w = std::max(0.0f, content.width - start);
    const bool rtl = rightToLeft();
    arrangeInCell(*label_, {rtl ? content.x : content.x + start, content.y, w, content.height}, rtl);
}

void ToolButton::paint(PaintContext& context) {
    const ToolBarStyle& s = style();
    paint::Painter& p = context.painter;
    const bool enabled = enabledInTree();
    const VisualState state{.hovered = hovered() && enabled, .pressed = pressed_ && hovered(), .disabled = !enabled};
    Color background = s.button.resolve(state);
    const bool checked = action_->checked() && !state.pressed;
    if (checked)
        background = state.hovered ? withAlpha(s.checked, std::min(1.0f, s.checked.a * 1.5f)) : s.checked;
    // flat until the mouse is over it, then raised (pressed or checked, sunk)
    const Duration fast = context.ui.theme.motion.fast;
    background_.to(scheduler(), background, fast);
    outline_.to(scheduler(), state.hovered || state.pressed || checked ? s.outline : withAlpha(s.outline, 0), fast);
    const Rect r{0, 0, size().width, size().height};
    press_.to(scheduler(), state.pressed || checked, context.ui.theme.motion);
    paintRaised(p, r, s.cornerRadius, background_.value(), outline_.value(), s.bevel, press_.value());
    ripple_.paint(p, r, s.cornerRadius, s.ripple);
    const Color ink = enabled ? s.icon : s.disabledIcon;
    if (!action_->icon().empty()) {
        // its icon, in the middle (or at the start, before its text)
        const float button = buttonSize(), icon = iconSize();
        const float x = label_ ? (rightToLeft() ? r.width - (button + icon) / 2 : (button - icon) / 2) : (r.width - icon) / 2;
        // a monochrome one in the ink; one of its own colors faded when disabled
        // Use the destination fill so a hover animation does not rasterize an SVG for every intermediate shade.
        const Color surface = mix(s.background, background, background.a);
        const bool mono = action_->icon().monochrome();
        const Color tint = mono ? (enabled ? toolIconInk(ink, surface) : ink) : Color{1, 1, 1, enabled ? 1.0f : s.disabledIconOpacity};
        // On an idle light toolbar, pale fills and white details provide contrast within the artwork itself.
        const bool adaptArtwork = enabled && !mono && (checked || state.hovered || state.pressed || context.ui.theme.isDark());
        action_->icon().draw(context, {x, (r.height - icon) / 2, icon, icon}, tint,
                             adaptArtwork ? std::optional{surface} : std::nullopt);
    }
    if (label_)
        label_->setColor(ink);
}

void ToolButton::onMouse(MouseEvent& event) {
    if (event.button != platform::MouseButton::Left || event.type == MouseEventType::Wheel || event.type == MouseEventType::Move)
        return;
    event.handled = true;
    if (event.type == MouseEventType::Press) {
        pressed_ = true;
        if (const UiContext* ui = context(); ui && style().ripple.a > 0)
            ripple_.start(scheduler(), event.position, ui->theme.motion.ripple);
    } else {
        const bool over = Rect{0, 0, size().width, size().height}.contains(event.position);
        if (std::exchange(pressed_, false) && over)
            action_->trigger();
    }
    invalidatePaint();
}

void ToolButton::onHoverChanged(bool) {
    invalidatePaint();
}

void ToolButton::onRootChanged() {
    update();
}

void ToolButton::onLanguageChanged() {
    update();
}

// ---- the bar ----

ToolBar::ToolBar() {
    setAlignment(Alignment::Stretch, Alignment::Start);
    moreAction_ = std::make_shared<Action>("More", [this] { showOverflow(); });
    moreAction_->setIcon(moreIcon());
    more_ = &add(std::make_unique<ToolButton>(moreAction_));
}

ToolBar::~ToolBar() {
    if (registered_)
        registered_->removeShortcuts(this);
}

const ToolBarStyle& ToolBar::style() const {
    return toolStyle(*this);
}

ToolButton& ToolBar::addAction(std::shared_ptr<Action> action, bool showText) {
    auto button = std::make_unique<ToolButton>(action, showText);
    button->setSizes(buttonSize_, iconSize_);
    ToolButton& added = *button;
    addItem(std::move(button), std::move(action));
    return added;
}

void ToolBar::addSeparator() {
    items_.push_back({});
    invalidateLayout();
}

void ToolBar::addItem(std::unique_ptr<Widget> widget, std::shared_ptr<Action> action) {
    // before the menu of what does not fit, which stays the last
    const auto at = static_cast<std::size_t>(std::find_if(children().begin(), children().end(), [&](const auto& c) { return c.get() == more_; }) -
                                             children().begin());
    Widget& added = addChild(std::move(widget), at);
    items_.push_back({&added, std::move(action)});
    registerShortcuts();
}

std::vector<std::shared_ptr<Action>> ToolBar::overflow() const {
    std::vector<std::shared_ptr<Action>> result;
    for (const Item& item : items_) {
        if (!item.shown && item.action)
            result.push_back(item.action);
    }
    return result;
}

void ToolBar::showOverflow() {
    std::vector<MenuItem> menu;
    for (const std::shared_ptr<Action>& action : overflow())
        menu.push_back({.action = action});
    if (!menu.empty())
        showMenu(*more_, {0, 0, more_->size().width, more_->size().height}, std::move(menu));
}

void ToolBar::registerShortcuts() {
    UiRoot* now = root();
    if (registered_ && registered_ != now)
        registered_->removeShortcuts(this);
    registered_ = now;
    if (!now)
        return;
    std::vector<std::shared_ptr<Action>> actions;
    for (const Item& item : items_) {
        if (item.action && !item.action->shortcut().empty())
            actions.push_back(item.action);
    }
    now->addShortcuts(this, std::move(actions));
}

void ToolBar::setButtonSizes(std::optional<float> buttonSize, std::optional<float> iconSize) {
    buttonSize_ = buttonSize;
    iconSize_ = iconSize;
    for (const auto& child : children())
        if (auto* button = dynamic_cast<ToolButton*>(child.get()))
            button->setSizes(buttonSize, iconSize);
    invalidateLayout();
}

Size ToolBar::measureContent(Size) {
    const ToolBarStyle& s = style();
    float width = 0, height = buttonSize();
    for (const Item& item : items_) {
        const Size size = item.widget ? item.widget->measure({unbounded, unbounded}) : Size{separatorWidth, 0};
        width += size.width + s.spacing;
        height = std::max(height, size.height);
    }
    return {width + 2 * s.padding, height + 2 * s.padding};
}

void ToolBar::arrangeContent(const Rect& content) {
    const ToolBarStyle& s = style();
    const bool rtl = rightToLeft();
    const float moreWidth = more_->measure({unbounded, unbounded}).width;
    float total = 0;
    for (const Item& item : items_)
        total += (item.widget ? item.widget->desiredSize().width : separatorWidth) + s.spacing;
    // all of them, or as many as fit before the menu of the others
    const bool all = total - s.spacing <= content.width - 2 * s.padding;
    const float limit = all ? content.width - s.padding : content.width - s.padding - moreWidth - s.spacing;
    float x = s.padding;
    bool fits = true;
    for (Item& item : items_) {
        const Size size = item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0};
        fits = fits && x + size.width <= limit;
        item.shown = fits;
        const float h = std::min(size.height > 0 ? size.height : buttonSize(), content.height - 2 * s.padding);
        const float left = rtl ? content.width - x - size.width : x;
        if (item.widget) {
            if (fits)
                item.widget->arrange({content.x + left, content.y + (content.height - h) / 2, size.width, h});
            else
                item.widget->arrange({parkedAt, 0, size.width, h});
        }
        item.x = content.x + left + size.width / 2;
        if (fits)
            x += size.width + s.spacing;
    }
    if (all) {
        more_->arrange({parkedAt, 0, moreWidth, buttonSize()});
    } else {
        const float left = rtl ? s.padding : content.width - s.padding - moreWidth;
        more_->arrange({content.x + left, content.y + (content.height - buttonSize()) / 2, moreWidth, buttonSize()});
    }
}

void ToolBar::paint(PaintContext& context) {
    const ToolBarStyle& s = style();
    paint::Painter& p = context.painter;
    const Rect all{0, 0, size().width, size().height};
    p.fillRect(all, s.background);
    for (const Item& item : items_) {
        if (!item.widget && item.shown)
            p.fillRect({std::round(item.x), s.padding + 6, 1, size().height - 2 * (s.padding + 6)}, s.separator);
    }
}

void ToolBar::onRootChanged() {
    registerShortcuts();
}

} // namespace glw
