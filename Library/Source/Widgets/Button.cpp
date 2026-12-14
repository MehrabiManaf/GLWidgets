// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Button.hpp>

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <utility>

namespace glw {

Button::Button(Props props) : onClick_(std::move(props.onClick)), style_(std::move(props.style)) {
    setFocusable(true);
    setAlignment(Alignment::Start, Alignment::Center);
    label_ = &add(std::make_unique<Label>(Label::Props{.text = std::move(props.text), .alignment = text::TextAlignment::Center}));
    applyStyle();
}

Button::Button(LocalizedText text, std::function<void()> onClick) : Button(Props{std::move(text), std::move(onClick), {}}) {}

void Button::setText(LocalizedText text) {
    label_->setText(std::move(text));
}

const LocalizedText& Button::text() const {
    return label_->text();
}

void Button::setOnClick(std::function<void()> onClick) {
    onClick_ = std::move(onClick);
}

void Button::setStyle(std::optional<ButtonStyle> style) {
    style_ = std::move(style);
    applyStyle();
}

const ButtonStyle& Button::style() const {
    if (style_)
        return *style_;
    if (const UiContext* ui = context())
        return ui->theme.button;
    static const ButtonStyle unstyled = Theme::dark().button;      // not shown yet: what it will most likely look like
    return unstyled;
}

void Button::applyStyle() {
    setPadding(style().padding);
    invalidatePaint();
}

void Button::onRootChanged() {
    applyStyle();
}

void Button::onStyleChanged() {
    applyStyle();
}

VisualState Button::state() const {
    return {.hovered = hovered(), .pressed = pressed_ && hovered(), .focused = hasFocus(), .disabled = !enabledInTree()};
}

void Button::click() {
    // a copy: the handler may replace itself
    if (const auto handler = onClick_)
        handler();
}

void Button::onMouse(MouseEvent& event) {
    if (event.button != platform::MouseButton::Left || event.type == MouseEventType::Move || event.type == MouseEventType::Wheel)
        return;
    event.handled = true;
    if (event.type == MouseEventType::Press) {
        pressed_ = true;
        ripple(event.position);
        invalidatePaint();
        return;
    }
    const bool wasPressed = std::exchange(pressed_, false);
    invalidatePaint();
    if (wasPressed && Rect{0, 0, size().width, size().height}.contains(event.position))
        click();
}

void Button::onKey(KeyEvent& event) {
    if (event.pressed && !event.repeat && (event.key == platform::Key::Enter || event.key == platform::Key::Space)) {
        event.handled = true;
        ripple({size().width / 2, size().height / 2});
        click();
    }
}

void Button::onHoverChanged(bool) {
    invalidatePaint();
}

void Button::onFocusChanged(bool) {
    invalidatePaint();
}

void Button::paint(PaintContext& context) {
    const ButtonStyle& s = style();
    const VisualState v = state();
    const Rect r{0, 0, size().width, size().height};
    const Duration fast = context.ui.theme.motion.fast;
    background_.to(scheduler(), s.background.resolve(v), fast);
    border_.to(scheduler(), s.borderWidth > 0 ? s.border.resolve(v) : Color{0, 0, 0, 0}, fast);
    glow_.to(scheduler(), v.focused ? s.focusRing : withAlpha(s.focusRing, 0), context.ui.theme.motion.normal);
    std::optional<paint::Painter::Mark> face;
    if (s.hoverLift > 0) {
        hoverLift_.animateTo(scheduler(), v.hovered && !v.disabled && !v.pressed ? 1.0f : 0.0f, fast);
        if (hoverLift_.value() > 0)
            face = context.painter.mark();
    }
    paintFocusGlow(context.painter, r, s.cornerRadius, glow_.value());
    press_.to(scheduler(), v.pressed, context.ui.theme.motion);
    paintRaised(context.painter, r, s.cornerRadius, background_.value(), border_.value(), s.bevel, press_.value());
    ripple_.paint(context.painter, r.inflated(-1), std::max(0.0f, s.cornerRadius - 1), s.ripple);
    contentOffset_ = {};
    if (face) {
        auto& painter = context.painter;
        const float height = s.hoverLift * hoverLift_.value();
        const Point center = painter.transform().map(r.center());
        const float angle = height / std::max(80.0f, r.width);
        painter.place(*face, center, {.lift = height, .turn = paint::Quaternion::axisAngle({-0.4f, 1, 0}, angle)});
        // Move all content with the face's center before drawing it. The text
        // renderer can then align each glyph to the target's pixel grid.
        if (painter.transform().scale > 0)
            contentOffset_ = painter.transform().unmap(painter.project({center.x, center.y, height})) - r.center();
    }
    label_->setColor(s.text.resolve(v));
}

void Button::ripple(Point at) {
    if (const UiContext* ui = context(); ui && style().ripple.a > 0)
        ripple_.start(scheduler(), at, ui->theme.motion.ripple);
}

} // namespace glw
