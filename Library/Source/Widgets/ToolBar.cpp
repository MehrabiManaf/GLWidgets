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
#include <GLWidgets/Widgets/Splitter.hpp>

#include <algorithm>
#include <array>
#include <ranges>

namespace glw {

namespace {

constexpr auto visibleItems = std::views::filter([](const auto& item) {
    return !item.action || item.action->visible();
});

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
    setVisible(action_->visible());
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

Size ToolButton::sizeForButton(float button, float iconSide) const {
    if (!label_)
        return {button, button};
    const Size text = label_->measure({unbounded, unbounded});
    const float icon = action_->icon().empty() ? 0.0f : iconSide + textGap;
    return {std::max(button, (button - iconSide) / 2 * 2 + icon + text.width), std::max(button, text.height)};
}

Size ToolButton::measureContent(Size) {
    return sizeForButton(buttonSize(), iconSize());
}

Size ToolButton::leastSize() const {
    const auto needed = sizeForButton(buttonSize(), iconSize());
    const auto own = minimumSize();
    return {std::max(own.width, needed.width), std::max(own.height, needed.height)};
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
    if (!action && !dynamic_cast<ToolButton*>(widget.get())) {
        const auto horizontal = widget->horizontalSizePolicy(), vertical = widget->verticalSizePolicy();
        widget->setSizePolicy(horizontal == SizePolicy::Automatic ? SizePolicy::Preferred : horizontal,
            vertical == SizePolicy::Automatic ? SizePolicy::Preferred : vertical);
    }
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
        if (!item.shown && item.action && item.action->visible())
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

void ToolBar::setOrientation(Orientation orientation) {
    if (orientation_ == orientation) return;
    orientation_ = orientation;
    invalidateLayout();
}

void ToolBar::setWrapping(bool enabled) {
    wrapping_ = enabled;
    setClipsChildren(enabled);
    setAlignment(Alignment::Stretch, enabled ? Alignment::Stretch : Alignment::Start);
    if (enabled) {
        setButtonSizes(24.0f, 16.0f);
        setMargin(Insets::all(2));
        setMinimumSize({32, 32});
        setMaximumSize({unbounded, unbounded});
    } else {
        setMinimumSize({});
        setMaximumSize({unbounded, unbounded});
    }
    invalidateLayout();
}

bool ToolBar::dockedVertically() const {
    for (auto* widget = parent(); widget; widget = widget->parent())
        if (auto* split = dynamic_cast<Splitter*>(widget)) return split->orientation() == Orientation::Horizontal;
    return false;
}

SizePolicy ToolBar::horizontalSizePolicy() const {
    const auto policy = Widget::horizontalSizePolicy();
    return policy != SizePolicy::Automatic || !wrapping_ ? policy : dockedVertically() ? SizePolicy::Preferred : SizePolicy::Expanding;
}

SizePolicy ToolBar::verticalSizePolicy() const {
    const auto policy = Widget::verticalSizePolicy();
    return policy != SizePolicy::Automatic || !wrapping_ ? policy : dockedVertically() ? SizePolicy::Expanding : SizePolicy::Preferred;
}

Size ToolBar::sizeHint() const {
    auto hint = Widget::sizeHint();
    if (wrapping_ && arrangedVertical_ == dockedVertically()) {
        if (dockedVertically() && size().width > 0) hint.width = size().width;
        if (!dockedVertically() && size().height > 0) hint.height = size().height;
    }
    return hint;
}

Size ToolBar::leastSize() const {
    if (!wrapping_) return Widget::leastSize();
    Size result{24, 24};
    for (const auto& item : items_ | visibleItems) {
        if (!item.widget) continue;
        auto least = item.widget->minimumLayoutSize();
        if (auto* button = dynamic_cast<ToolButton*>(item.widget)) {
            const auto compact = button->sizeForButton(24, 16);
            least = {std::max(compact.width, button->minimumSize().width), std::max(compact.height, button->minimumSize().height)};
        }
        result.width = std::max(result.width, least.width);
        result.height = std::max(result.height, least.height);
    }
    const auto own = minimumSize();
    return {std::max(own.width, result.width + 2 * style().padding),
        std::max(own.height, result.height + 2 * style().padding)};
}

Size ToolBar::greatestSize(Size available) const {
    if (!wrapping_) return maximumSize();
    const auto& s = style();
    const bool vertical = dockedVertically();
    if (vertical) std::swap(available.width, available.height);
    float cross = 32;
    for (float side = 48; side >= 24; --side) {
        float x = s.padding, y = s.padding, rowHeight = side;
        bool fits = true;
        for (const auto& item : items_ | visibleItems) {
            auto size = item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0};
            if (auto* button = dynamic_cast<ToolButton*>(item.widget))
                size = button->sizeForButton(side, side * (2.0f / 3.0f));
            if (vertical) std::swap(size.width, size.height);
            if (item.widget && !dynamic_cast<ToolButton*>(item.widget)) {
                if (vertical) size.height = std::min(size.height, 160.0f - 2 * s.padding);
                else size.width = std::min(size.width, std::max(0.0f, available.width - 2 * s.padding));
            }
            if (x > s.padding && x + size.width + s.padding > available.width) {
                x = s.padding;
                y += rowHeight + s.spacing;
                rowHeight = side;
            }
            rowHeight = std::max(rowHeight, size.height);
            fits = fits && x + size.width + s.padding <= available.width;
            x += size.width + s.spacing;
        }
        cross = std::min(160.0f, y + rowHeight + s.padding);
        if (fits && y + rowHeight + s.padding <= 160) break;
    }
    return vertical ? Size{cross, unbounded} : Size{unbounded, cross};
}

Size ToolBar::measureContent(Size available) {
    if (wrapping_) {
        const auto& s = style();
        const bool vertical = dockedVertically();
        if (vertical) std::swap(available.width, available.height);
        const float width = std::min(640.0f, available.width);
        float x = s.padding, y = s.padding, rowHeight = 24;
        for (const auto& item : items_ | visibleItems) {
            auto size = item.widget ? item.widget->measure({unbounded, unbounded}) : Size{separatorWidth, 0};
            // Preferred size stays compact as the actual buttons grow with the panel.
            if (auto* button = dynamic_cast<ToolButton*>(item.widget))
                size = button->sizeForButton(24, 16);
            if (vertical) std::swap(size.width, size.height);
            if (item.widget && !dynamic_cast<ToolButton*>(item.widget)) {
                if (vertical) size.height = std::min(size.height, 160.0f - 2 * s.padding);
                else size.width = std::min(size.width, std::max(0.0f, width - 2 * s.padding));
            }
            if (x > s.padding && x + size.width + s.padding > width) {
                x = s.padding;
                y += rowHeight + s.spacing;
                rowHeight = 24;
            }
            x += size.width + s.spacing;
            rowHeight = std::max(rowHeight, size.height);
        }
        const float cross = std::min(160.0f, y + rowHeight + s.padding);
        return vertical ? Size{cross, width} : Size{width, cross};
    }
    const ToolBarStyle& s = style();
    float width = 0, height = buttonSize();
    for (const Item& item : items_ | visibleItems) {
        const Size size = item.widget ? item.widget->measure({unbounded, unbounded}) : Size{separatorWidth, 0};
        width += (orientation_ == Orientation::Horizontal ? size.width : size.height) + s.spacing;
        height = std::max(height, orientation_ == Orientation::Horizontal ? size.height : size.width);
    }
    if (orientation_ == Orientation::Vertical) return {height + 2 * s.padding, width + 2 * s.padding};
    return {width + 2 * s.padding, height + 2 * s.padding};
}

void ToolBar::arrangeContent(const Rect& viewport) {
    const bool vertical = wrapping_ && dockedVertically();
    arrangedVertical_ = vertical;
    const Rect content = vertical ? Rect{viewport.y, viewport.x, viewport.height, viewport.width} : viewport;
    const auto layoutSize = [vertical](Size size) {
        if (vertical) std::swap(size.width, size.height);
        return size;
    };
    const auto fitControl = [&](Widget* widget, Size size, float side) {
        if (widget && !dynamic_cast<ToolButton*>(widget)) {
            const float padding = 2 * style().padding;
            if (vertical) size.height = std::min(size.height, side);
            else size.width = std::min(size.width, std::max(0.0f, content.width - padding));
            const auto minimum = layoutSize(widget->minimumLayoutSize());
            size.width = std::max(size.width, minimum.width);
            size.height = std::max(size.height, minimum.height);
        }
        return size;
    };
    const auto place = [&](Widget& widget, Rect rect) {
        if (vertical) {
            std::swap(rect.x, rect.y);
            std::swap(rect.width, rect.height);
            if (rightToLeft()) rect.x = viewport.right() - (rect.x - viewport.x) - rect.width;
        }
        widget.arrange(rect);
    };
    if (wrapping_) {
        const auto& s = style();
        const float height = std::min(content.height, 160.0f);
        // Fit complete rows first, then use overflow at the minimum button size.
        float side = 24;
        for (float candidate = 48; candidate >= 24; --candidate) {
            float x = s.padding, y = s.padding, rowHeight = candidate;
            bool fits = true;
            for (const auto& item : items_ | visibleItems) {
                auto size = item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0};
                if (auto* button = dynamic_cast<ToolButton*>(item.widget))
                    size = button->sizeForButton(candidate, candidate * (2.0f / 3.0f));
                size = fitControl(item.widget, layoutSize(size), candidate);
                if (x > s.padding && x + size.width + s.padding > content.width) {
                    x = s.padding;
                    y += rowHeight + s.spacing;
                    rowHeight = candidate;
                }
                rowHeight = std::max(rowHeight, size.height);
                fits = fits && x + size.width + s.padding <= content.width && y + size.height + s.padding <= height;
                x += size.width + s.spacing;
            }
            if (fits) { side = candidate; break; }
        }
        setButtonSizes(side, side * (2.0f / 3.0f));
        for (auto& item : items_ | visibleItems)
            if (item.widget) item.widget->measure({unbounded, unbounded});
        const auto more = layoutSize(more_->measure({unbounded, unbounded}));
        float testX = s.padding, testY = s.padding, testHeight = buttonSize();
        bool allFit = true;
        for (const auto& item : items_ | visibleItems) {
            const auto size = fitControl(item.widget, layoutSize(item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0}), buttonSize());
            if (testX > s.padding && testX + size.width + s.padding > content.width) {
                testX = s.padding;
                testY += testHeight + s.spacing;
                testHeight = buttonSize();
            }
            testHeight = std::max(testHeight, size.height);
            allFit = allFit && testY + size.height + s.padding <= height && testX + size.width + s.padding <= content.width;
            testX += size.width + s.spacing;
        }
        // Determine each row's thickness before placing its preferred-size controls.
        std::vector<float> rowHeights{buttonSize()};
        float rowX = s.padding;
        for (const auto& item : items_ | visibleItems) {
            const auto size = fitControl(item.widget, layoutSize(item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0}), buttonSize());
            if (rowX > s.padding && rowX + size.width + s.padding > content.width) {
                rowX = s.padding;
                rowHeights.push_back(buttonSize());
            }
            rowHeights.back() = std::max(rowHeights.back(), size.height);
            rowX += size.width + s.spacing;
        }
        std::size_t row = 0;
        float x = s.padding, y = s.padding, rowHeight = rowHeights.front();
        bool fits = true;
        for (auto& item : items_ | visibleItems) {
            const auto size = fitControl(item.widget, layoutSize(item.widget ? item.widget->desiredSize() : Size{separatorWidth, 0}), buttonSize());
            if (x > s.padding && x + size.width + s.padding > content.width) {
                x = s.padding;
                y += rowHeight + s.spacing;
                rowHeight = rowHeights[++row];
            }
            rowHeight = std::max(rowHeight, size.height);
            const bool lastRow = y + rowHeight * 2 + s.spacing + s.padding > height;
            fits = fits && y + size.height + s.padding <= height &&
                x + size.width + s.padding + (lastRow && !allFit ? more.width + s.spacing : 0) <= content.width;
            item.shown = fits;
            item.x = x + size.width / 2;
            item.y = y;
            if (item.widget) place(*item.widget, {fits ? content.x + (!vertical && rightToLeft() ? content.width - x - size.width : x) : parkedAt,
                content.y + y + (rowHeight - size.height) / 2, size.width, size.height});
            x += size.width + s.spacing;
        }
        place(*more_, {fits ? parkedAt : content.x + (!vertical && rightToLeft() ? s.padding : std::max(s.padding, content.width - more.width - s.padding)),
            content.y + std::max(s.padding, height - more.height - s.padding), more.width, more.height});
        return;
    }
    if (orientation_ == Orientation::Vertical) {
        const auto& s = style();
        const float moreHeight = more_->measure({unbounded, unbounded}).height;
        float total = 0;
        for (const auto& item : items_ | visibleItems) total += (item.widget ? item.widget->desiredSize().height : separatorWidth) + s.spacing;
        const bool all = total - s.spacing <= content.height - 2 * s.padding;
        const float limit = content.height - s.padding - (all ? 0 : moreHeight + s.spacing);
        float y = s.padding;
        bool fits = true;
        for (auto& item : items_ | visibleItems) {
            const float h = item.widget ? item.widget->desiredSize().height : separatorWidth;
            fits = fits && y + h <= limit;
            item.shown = fits;
            item.x = y + h / 2;
            if (item.widget) item.widget->arrange({content.x + s.padding, fits ? content.y + y : parkedAt,
                std::max(0.0f, content.width - 2 * s.padding), h});
            if (fits) y += h + s.spacing;
        }
        more_->arrange({content.x + s.padding, all ? parkedAt : content.bottom() - s.padding - moreHeight,
            std::max(0.0f, content.width - 2 * s.padding), moreHeight});
        return;
    }
    const ToolBarStyle& s = style();
    const bool rtl = rightToLeft();
    const float moreWidth = more_->measure({unbounded, unbounded}).width;
    float total = 0;
    for (const Item& item : items_ | visibleItems)
        total += (item.widget ? item.widget->desiredSize().width : separatorWidth) + s.spacing;
    // all of them, or as many as fit before the menu of the others
    const bool all = total - s.spacing <= content.width - 2 * s.padding;
    const float limit = all ? content.width - s.padding : content.width - s.padding - moreWidth - s.spacing;
    float x = s.padding;
    bool fits = true;
    for (Item& item : items_ | visibleItems) {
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
    for (const Item& item : items_ | visibleItems) {
        if (!item.widget && item.shown && wrapping_) {
            if (dockedVertically())
                p.fillRect({rightToLeft() ? size().width - item.y - buttonSize() + 6 : item.y + 6, std::round(item.x), buttonSize() - 12, 1}, s.separator);
            else p.fillRect({std::round(item.x), item.y + 6, 1, buttonSize() - 12}, s.separator);
        }
        else if (!item.widget && item.shown && orientation_ == Orientation::Vertical)
            p.fillRect({s.padding + 6, std::round(item.x), size().width - 2 * (s.padding + 6), 1}, s.separator);
        else if (!item.widget && item.shown)
            p.fillRect({std::round(item.x), s.padding + 6, 1, size().height - 2 * (s.padding + 6)}, s.separator);
    }
}

void ToolBar::onRootChanged() {
    registerShortcuts();
}

} // namespace glw
