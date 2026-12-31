// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/ProgressBar.hpp>
#include <GLWidgets/Widgets/Slider.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/Locale.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace glw {

Range::Range(double low, double high, double initial, Orientation direction) {
    setRange(low, high);
    setValue(initial);
    setOrientation(direction);
}

void Range::setRange(double low, double high) {
    if (!std::isfinite(low) || !std::isfinite(high) || !std::isfinite(high - low)) return;
    if (high < low) std::swap(low, high);
    if (low == minimum_ && high == maximum_) return;
    minimum_ = low;
    maximum_ = high;
    value_ = std::clamp(value_, low, high);
    invalidatePaint();
}

void Range::setValue(double value) {
    if (!std::isfinite(value)) return;
    value = std::clamp(value, minimum_, maximum_);
    if (value == value_) return;
    value_ = value;
    invalidatePaint();
}

double Range::fraction() const {
    return maximum_ > minimum_ ? (value_ - minimum_) / (maximum_ - minimum_) : 0;
}

void Range::setOrientation(Orientation direction) {
    orientation_ = direction;
    const auto grow = SizePolicy::Expanding, fit = SizePolicy::Preferred;
    setSizePolicy(vertical() ? fit : grow, vertical() ? grow : fit);
    setAlignment(vertical() ? Alignment::Center : Alignment::Stretch,
                 vertical() ? Alignment::Stretch : Alignment::Center);
    invalidateLayout();
}

Size Range::measureContent(Size) {
    return vertical() ? Size{26, 160} : Size{160, 26};
}

Rect Range::fillArea(Rect track) const {
    const float part = static_cast<float>(fraction());
    if (vertical()) {
        track.y += (1 - part) * track.height;
        track.height *= part;
    } else {
        if (rightToLeft()) track.x += (1 - part) * track.width;
        track.width *= part;
    }
    return track;
}

ProgressBar::ProgressBar() : ProgressBar(Props{}) {}

ProgressBar::ProgressBar(Props props)
    : Range(props.minimum, props.maximum, props.value, props.orientation), showPercentage_(props.showPercentage) {}

void ProgressBar::setShowPercentage(bool show) {
    if (showPercentage_ == show) return;
    showPercentage_ = show;
    invalidateLayout();
}

Size ProgressBar::measureContent(Size available) {
    auto result = Range::measureContent(available);
    if (vertical() && showPercentage_) result.width = 48;
    return result;
}

void ProgressBar::paint(PaintContext& context) {
    const auto& theme = context.ui.theme;
    const auto& style = theme.checkBox;
    const VisualState state{.disabled = !enabledInTree()};
    const Rect track{0, 0, size().width, size().height};
    if (track.width < 3 || track.height < 3) return;
    const float r = std::min({theme.button.cornerRadius, track.width / 2, track.height / 2});
    auto& p = context.painter;
    paintSunken(p, track, r, style.background.resolve(state), style.border.resolve(state), style.bevel);
    const auto bar = fillArea(track.inflated(-1));
    if (bar.width > 0 && bar.height > 0)
        paintRaised(p, bar, std::min({r, bar.width / 2, bar.height / 2}), style.checkedBackground.resolve(state),
                    style.checkedBorder, style.checkedBevel);
    if (!showPercentage_) return;
    const auto caption = context.ui.translator.locale().number(fraction() * 100) + "%";
    const text::TextLayout label(caption, {{&context.ui.defaultFont()}, context.ui.theme.fontSize});
    if (label.size().width + 4 > track.width || label.size().height + 2 > track.height) return;
    const auto origin = track.center() - Point{label.size().width / 2, label.size().height / 2};
    // Draw each part of a digit once, even when the fill crosses the text.
    auto empty = track;
    if (vertical()) empty.height = bar.top();
    else if (rightToLeft()) empty.width = bar.left();
    else {
        empty.x = bar.right();
        empty.width -= empty.x;
    }
    p.pushClip(empty);
    context.drawText(label, origin, state.disabled ? theme.palette.disabledText : theme.palette.text);
    p.popClip();
    if (bar.width > 0 && bar.height > 0) {
        p.pushClip(bar);
        context.drawText(label, origin, theme.palette.onAccent);
        p.popClip();
    }
}

Slider::Slider() : Slider(Props{}) {}

Slider::Slider(Props props)
    : Range(props.minimum, props.maximum, props.value, props.orientation), onChanged_(std::move(props.onChanged)) {
    setFocusable(true);
    setStep(props.step);
}

void Slider::setStep(double step) {
    if (std::isfinite(step) && step >= 0) step_ = step;
}

float Slider::radius() const {
    return std::min({8.0f, size().width / 2, size().height / 2});
}

void Slider::paint(PaintContext& context) {
    const float r = radius();
    if (r < 1) return;
    const auto& style = context.ui.theme.checkBox;
    const VisualState state{.hovered = hovered(), .pressed = dragging_, .focused = hasFocus(), .disabled = !enabledInTree()};
    auto& p = context.painter;
    const float line = std::min(6.0f, r);
    const auto center = Point{size().width / 2, size().height / 2};
    const Rect track = vertical() ? Rect{center.x - line / 2, r, line, size().height - 2 * r} :
                                    Rect{r, center.y - line / 2, size().width - 2 * r, line};
    const auto fill = fillArea(track);
    const auto color = style.checkedBackground.resolve(state);
    if (track.width > 0 && track.height > 0)
        paintSunken(p, track, line / 2, style.background.resolve(state), style.border.resolve(state), style.bevel);
    if (fill.width > 0 && fill.height > 0) p.fillRoundedRect(fill, line / 2, color);
    const Point at = vertical() ? Point{center.x, fill.top()} : Point{rightToLeft() ? fill.left() : fill.right(), center.y};
    const Rect knob{at.x - r, at.y - r, 2 * r, 2 * r};
    if (state.focused) paintFocusGlow(p, knob, r, style.focusRing);
    paintRaised(p, knob, r, color, style.checkedBorder, style.checkedBevel, dragging_ ? 1.0f : 0.0f);
    p.fillCircle(at, r * 0.33f, style.check);
}

void Slider::change(double next) {
    const double previous = value();
    setValue(next);
    if (previous != value() && onChanged_) onChanged_(value());
}

void Slider::position(Point at) {
    const double length = (vertical() ? size().height : size().width) - 2 * radius();
    if (length <= 0) return;
    const double distance = vertical() ? size().height - at.y : rightToLeft() ? size().width - at.x : at.x;
    const double t = std::clamp((distance - radius()) / length, 0.0, 1.0);
    const double span = maximum() - minimum();
    const double offset = t * span;
    if (step_ == 0) return change(std::lerp(minimum(), maximum(), t));
    const double nearest = std::round(offset / step_) * step_;
    change(span - offset <= std::abs(nearest - offset) ? maximum() : minimum() + nearest);
}

void Slider::advance(int steps) {
    const double delta = step_ > 0 ? step_ : (maximum() - minimum()) / 100;
    if (delta <= 0) return;
    const double index = (value() - minimum()) / delta;
    const double from = steps > 0 ? std::floor(index + 1e-10) : std::ceil(index - 1e-10);
    change(minimum() + (from + steps) * delta);
}

void Slider::onPreviewMouse(MouseEvent& event) {
    // Captured moves bypass preview. A routed move means the window lost capture.
    if (dragging_ && event.type == MouseEventType::Move) {
        dragging_ = false;
        invalidatePaint();
    }
}

void Slider::onMouse(MouseEvent& event) {
    if (!enabledInTree()) return;
    if (event.type == MouseEventType::Wheel && hasFocus() && event.wheelDelta.y != 0) {
        advance(event.wheelDelta.y > 0 ? 1 : -1);
    } else if (event.type == MouseEventType::Press && event.button == platform::MouseButton::Left) {
        dragging_ = true;
        invalidatePaint();
        position(event.position);
    } else if (event.type == MouseEventType::Move && dragging_) {
        position(event.position);
    } else if (event.type == MouseEventType::Release && event.button == platform::MouseButton::Left && dragging_) {
        dragging_ = false;
        invalidatePaint();
    } else return;
    event.handled = true;
}

void Slider::onKey(KeyEvent& event) {
    if (!event.pressed || !enabledInTree()) return;
    using platform::Key;
    switch (event.key) {
    case Key::Home: change(minimum()); break;
    case Key::End: change(maximum()); break;
    case Key::Left: advance(rightToLeft() ? 1 : -1); break;
    case Key::Right: advance(rightToLeft() ? -1 : 1); break;
    case Key::Up: advance(1); break;
    case Key::Down: advance(-1); break;
    case Key::PageUp: advance(10); break;
    case Key::PageDown: advance(-10); break;
    default: return;
    }
    event.handled = true;
}

void Slider::onFocusChanged(bool focused) {
    if (!focused) dragging_ = false;
    invalidatePaint();
}

} // namespace glw
