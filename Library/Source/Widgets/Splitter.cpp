// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Splitter.hpp>

#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/Docking.hpp>

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>

namespace glw {

Splitter::Splitter() : Splitter(Props{}) {}

Splitter::Splitter(Props props) : orientation_(props.orientation), style_(std::move(props.style)) {}

void Splitter::setStyle(std::optional<SplitterStyle> style) {
    style_ = std::move(style);
    invalidateLayout();
}

const SplitterStyle& Splitter::style() const {
    if (style_)
        return *style_;
    if (const UiContext* ui = context())
        return ui->theme.splitter;
    static const SplitterStyle unstyled = Theme::dark().splitter;
    return unstyled;
}

std::vector<Widget*> Splitter::panes() const {
    std::vector<Widget*> result;
    for (const auto& child : children()) {
        if (child->visible())
            result.push_back(child.get());
    }
    return result;
}

namespace {
bool expands(SizePolicy policy) {
    return policy == SizePolicy::Automatic || policy == SizePolicy::Expanding ||
        policy == SizePolicy::MinimumExpanding || policy == SizePolicy::Minimum || policy == SizePolicy::Ignored;
}
}

SizePolicy Splitter::horizontalSizePolicy() const {
    const auto own = Widget::horizontalSizePolicy();
    if (own != SizePolicy::Automatic) return own;
    for (const auto* pane : panes()) if (expands(pane->horizontalSizePolicy())) return SizePolicy::Expanding;
    return SizePolicy::Preferred;
}
SizePolicy Splitter::verticalSizePolicy() const {
    const auto own = Widget::verticalSizePolicy();
    if (own != SizePolicy::Automatic) return own;
    for (const auto* pane : panes()) if (expands(pane->verticalSizePolicy())) return SizePolicy::Expanding;
    return SizePolicy::Preferred;
}
Size Splitter::sizeHint() const {
    Size hint{};
    const auto list = panes();
    float along = style().thickness * static_cast<float>(list.empty() ? 0 : list.size() - 1), across = 0;
    for (const auto* pane : list) {
        const auto size = pane->sizeHint();
        const auto margin = pane->margin();
        along += orientation_ == Orientation::Horizontal ? size.width + margin.horizontal() : size.height + margin.vertical();
        across = std::max(across, orientation_ == Orientation::Horizontal ? size.height + margin.vertical() : size.width + margin.horizontal());
    }
    hint = orientation_ == Orientation::Horizontal ? Size{along, across} : Size{across, along};
    return hint;
}

float Splitter::minimumOf(const Widget& pane) const {
    const Insets m = pane.margin();
    const Size least = pane.minimumLayoutSize();
    return orientation_ == Orientation::Horizontal ? least.width + m.horizontal() : least.height + m.vertical();
}

float Splitter::maximumOf(const Widget& pane) const {
    const auto margin = pane.margin();
    const auto size = pane.maximumLayoutSize({std::max(0.0f, content_.width - margin.horizontal()), std::max(0.0f, content_.height - margin.vertical())});
    return std::max(minimumOf(pane), orientation_ == Orientation::Horizontal ? size.width + margin.horizontal() : size.height + margin.vertical());
}

Size Splitter::greatestSize(Size available) const {
    const bool horizontal = orientation_ == Orientation::Horizontal;
    const auto list = panes();
    float along = style().thickness * static_cast<float>(list.empty() ? 0 : list.size() - 1), across = 0;
    for (const auto* pane : list) {
        const auto margin = pane->margin();
        const auto limit = pane->maximumLayoutSize(available);
        along += horizontal ? limit.width + margin.horizontal() : limit.height + margin.vertical();
        across = std::max(across, horizontal ? limit.height + margin.vertical() : limit.width + margin.horizontal());
    }
    const auto own = maximumSize();
    return {std::min(own.width, horizontal ? along : across), std::min(own.height, horizontal ? across : along)};
}

void Splitter::resizePane(Widget& pane, float length, bool followingOnly) {
    const auto list = panes();
    const auto at = std::find(list.begin(), list.end(), &pane);
    if (at == list.end() || list.size() != lengths_.size()) return;
    const auto index = static_cast<std::size_t>(at - list.begin());
    const float wanted = std::clamp(length, minimumOf(pane), maximumOf(pane));
    float delta = wanted - lengths_[index];
    // Ordinary panes absorb chrome changes before another bounded toolbar does.
    for (const bool bounded : {false, true})
        for (std::size_t i = 0; i < list.size() && std::abs(delta) > 0.01f; ++i) {
            if (i == index || (followingOnly && i < index) || std::isfinite(maximumOf(*list[i])) != bounded) continue;
            const float transfer = delta > 0 ? std::min(delta, std::max(0.0f, lengths_[i] - minimumOf(*list[i]))) :
                -std::min(-delta, std::max(0.0f, maximumOf(*list[i]) - lengths_[i]));
            lengths_[i] -= transfer;
            lengths_[index] += transfer;
            delta -= transfer;
        }
    for (std::size_t i = 0; i < list.size(); ++i) list[i]->setStretch(std::max(1.0f, lengths_[i]));
}

Size Splitter::leastSize() const {
    const bool horizontal = orientation_ == Orientation::Horizontal;
    const auto list = panes();
    float along = style().thickness * static_cast<float>(list.empty() ? 0 : list.size() - 1), across = 0;
    for (const Widget* pane : list) {
        const Insets m = pane->margin();
        const Size least = pane->leastSize();
        along += horizontal ? least.width + m.horizontal() : least.height + m.vertical();
        across = std::max(across, horizontal ? least.height + m.vertical() : least.width + m.horizontal());
    }
    const Insets p = padding();
    const Size own = minimumSize();
    const Size needed = horizontal ? Size{along + p.horizontal(), across + p.vertical()} : Size{across + p.horizontal(), along + p.vertical()};
    return {std::max(own.width, needed.width), std::max(own.height, needed.height)};
}

float Splitter::along(Point p) const {
    if (orientation_ == Orientation::Vertical)
        return p.y - content_.y;
    return rightToLeft() ? content_.right() - p.x : p.x - content_.x;
}

Size Splitter::measureContent(Size available) {
    const bool horizontal = orientation_ == Orientation::Horizontal;
    const auto list = panes();
    float length = style().thickness * static_cast<float>(list.empty() ? 0 : list.size() - 1), across = 0;
    for (Widget* pane : list) {
        const Insets m = pane->margin();
        const Size s = pane->measure(horizontal ? Size{unbounded, std::max(0.0f, available.height - m.vertical())}
                                                : Size{std::max(0.0f, available.width - m.horizontal()), unbounded});
        length += horizontal ? s.width + m.horizontal() : s.height + m.vertical();
        across = std::max(across, horizontal ? s.height + m.vertical() : s.width + m.horizontal());
    }
    return horizontal ? Size{length, across} : Size{across, length};
}

void Splitter::arrangeContent(const Rect& content) {
    content_ = content;
    handles_.clear();
    starts_.clear();
    const auto oldPanes = arrangedPanes_;
    lengths_.clear();
    arrangedPanes_.clear();
    const auto list = panes();
    if (list.empty())
        return;
    const bool horizontal = orientation_ == Orientation::Horizontal;
    const bool rtl = rightToLeft();
    const float thickness = style().thickness;
    const float room = std::max(0.0f, (horizontal ? content.width : content.height) - thickness * static_cast<float>(list.size() - 1));

    // shares by stretch, then the panes below their minimum lengthened at the expense of the longest
    std::vector<float> shares;
    for (Widget* pane : list)
        shares.push_back(pane->stretch() > 0 ? pane->stretch() : 1.0f);
    float flexibleRoom = room, flexibleShares = 0;
    std::vector<bool> flexible(list.size(), false);
    for (std::size_t i = 0; i < list.size(); ++i) {
        const auto policy = horizontal ? list[i]->horizontalSizePolicy() : list[i]->verticalSizePolicy();
        if (expands(policy)) {
            flexible[i] = true;
            flexibleShares += shares[i];
            lengths_.push_back(0);
            continue;
        }
        const auto previous = std::find_if(oldPanes.begin(), oldPanes.end(), [&](const auto& old) { return old.first == list[i]; });
        const auto hint = list[i]->sizeHint();
        const auto margin = list[i]->margin();
        float wanted = horizontal ? hint.width + margin.horizontal() : hint.height + margin.vertical();
        // A handle sets explicit pixel shares. Honour that request before the
        // newly arranged content supplies its next preferred size.
        if (previous != oldPanes.end() && previous->second != list[i]->stretch())
            wanted = list[i]->stretch();
        lengths_.push_back(std::clamp(wanted, minimumOf(*list[i]), maximumOf(*list[i])));
        flexibleRoom -= lengths_.back();
    }
    for (std::size_t i = 0; i < list.size(); ++i)
        if (flexible[i]) lengths_[i] = flexibleShares > 0 ? std::max(0.0f, flexibleRoom) * shares[i] / flexibleShares : 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const float missing = minimumOf(*list[i]) - lengths_[i];
        if (missing <= 0)
            continue;
        const auto longest = std::max_element(lengths_.begin(), lengths_.end()) - lengths_.begin();
        if (static_cast<std::size_t>(longest) == i)
            continue;
        const float taken = std::min(missing, std::max(0.0f, lengths_[longest] - minimumOf(*list[longest])));
        lengths_[i] += taken;
        lengths_[longest] -= taken;
    }

    // Return space above a pane's maximum to panes that can use it.
    for (std::size_t i = 0; i < list.size(); ++i) {
        float excess = std::max(0.0f, lengths_[i] - maximumOf(*list[i]));
        for (std::size_t j = 0; j < list.size() && excess > 0; ++j) {
            if (i == j) continue;
            const float transfer = std::min(excess, std::max(0.0f, maximumOf(*list[j]) - lengths_[j]));
            lengths_[i] -= transfer;
            lengths_[j] += transfer;
            excess -= transfer;
        }
    }

    for (std::size_t i = 0; i < list.size(); ++i) lengths_[i] = std::min(lengths_[i], maximumOf(*list[i]));

    // A reparented group of bounded panes can retain pixel sizes whose sum is
    // smaller than its new cell. Give every usable dip back to its children.
    float unused = room - std::accumulate(lengths_.begin(), lengths_.end(), 0.0f);
    for (const bool bounded : {false, true})
        for (std::size_t i = 0; i < list.size() && unused > 0.01f; ++i) {
            if (std::isfinite(maximumOf(*list[i])) != bounded) continue;
            const float added = std::min(unused, std::max(0.0f, maximumOf(*list[i]) - lengths_[i]));
            lengths_[i] += added;
            unused -= added;
        }

    float surplus = std::max(0.0f, -unused);
    for (const bool bounded : {false, true})
        for (std::size_t i = 0; i < list.size() && surplus > 0.01f; ++i) {
            if (std::isfinite(maximumOf(*list[i])) != bounded) continue;
            const float removed = std::min(surplus, std::max(0.0f, lengths_[i] - minimumOf(*list[i])));
            lengths_[i] -= removed;
            surplus -= removed;
        }

    float position = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        arrangedPanes_.push_back({list[i], list[i]->stretch()});
        starts_.push_back(position);
        const float length = lengths_[i];
        const auto rect = [&](float start, float size) {
            if (!horizontal)
                return Rect{content.x, content.y + start, content.width, size};
            return Rect{rtl ? content.right() - start - size : content.x + start, content.y, size, content.height};
        };
        auto cell = rect(position, length);
        const auto hint = list[i]->sizeHint();
        const auto minimum = list[i]->minimumLayoutSize();
        if (horizontal && list[i]->verticalSizePolicy() == SizePolicy::Preferred)
            cell.height = std::min(cell.height, std::max(minimum.height, hint.height));
        if (!horizontal && list[i]->horizontalSizePolicy() == SizePolicy::Preferred)
            cell.width = std::min(cell.width, std::max(minimum.width, hint.width));
        arrangeInCell(*list[i], paneCell(*list[i], cell), rtl);
        position += length;
        if (i + 1 < list.size()) {
            handles_.push_back(rect(position, thickness));
            position += thickness;
        }
    }
}

std::optional<platform::Cursor> Splitter::cursorAt(Point point) const {
    if (dragging_ >= 0 || handleAt(point) >= 0)
        return orientation_ == Orientation::Horizontal ? platform::Cursor::ResizeHorizontal : platform::Cursor::ResizeVertical;
    return Widget::cursorAt(point);
}

int Splitter::handleAt(Point p) const {
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        if (handles_[i].contains(p))
            return static_cast<int>(i);
    }
    return -1;
}

void Splitter::paint(PaintContext& context) {
    const SplitterStyle& s = style();
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        const bool active = static_cast<int>(i) == dragging_ || static_cast<int>(i) == hoveredHandle_;
        const Rect& h = handles_[i];
        if (s.grooveWidth > 0 && s.groove.relief > 0) {
            // a groove along it; under the mouse or dragged, a bar raised out of it
            const float w = std::min(s.grooveWidth, orientation_ == Orientation::Horizontal ? h.width : h.height);
            const Rect bar = orientation_ == Orientation::Horizontal ? Rect{h.center().x - w / 2, h.y + 2, w, h.height - 4}
                                                                     : Rect{h.x + 2, h.center().y - w / 2, h.width - 4, w};
            if (active)
                paintRaised(context.painter, bar, w / 2, s.active, {0, 0, 0, 0}, s.groove);
            else
                paintSunken(context.painter, bar, w / 2, s.handle, {0, 0, 0, 0}, s.groove);
            continue;
        }
        // a line in the middle of the handle, thicker while it is under the mouse
        const float width = active ? 2.0f : 1.0f;
        const Rect line = orientation_ == Orientation::Horizontal ? Rect{h.center().x - width / 2, h.y, width, h.height}
                                                                  : Rect{h.x, h.center().y - width / 2, h.width, width};
        context.painter.fillRect(line, active ? s.active : s.handle);
    }
}

void Splitter::onMouse(MouseEvent& event) {
    switch (event.type) {
    case MouseEventType::Press: {
        const int handle = event.button == platform::MouseButton::Left ? handleAt(event.position) : -1;
        if (handle < 0)
            return;
        event.handled = true;
        if (event.clicks == 2) {
            shareEqually(static_cast<std::size_t>(handle));
            return;
        }
        // a drag takes over from the easing
        shared_.set(0);
        sharing_.reset();
        dragging_ = handle;
        grab_ = along(event.position) - (starts_[handle] + lengths_[handle]);
        event.handled = true;
        invalidatePaint();
        break;
    }
    case MouseEventType::Move: {
        if (dragging_ >= 0) {
            const auto list = panes();
            const auto i = static_cast<std::size_t>(dragging_);
            // the two panes around the handle share their room anew; the others keep theirs
            const float start = starts_[i];
            const float delta = along(event.position) - grab_ - start - lengths_[i];
            const bool forward = delta > 0;
            const auto capacity = [&](bool before, bool grow) {
                float total = 0;
                for (std::size_t k = 0; k < list.size(); ++k)
                    if ((k <= i) == before)
                        total += std::max(0.0f, grow ? maximumOf(*list[k]) - lengths_[k] : lengths_[k] - minimumOf(*list[k]));
                return total;
            };
            const float moved = std::min({std::abs(delta), capacity(forward, true), capacity(!forward, false)});
            const auto transfer = [&](bool before, bool grow) {
                float remaining = moved;
                for (const bool bounded : {false, true})
                    for (std::size_t step = 0; step < list.size() && remaining > 0.01f; ++step) {
                        if (grow && bounded) break;
                        const auto k = before ? list.size() - 1 - step : step;
                        if ((k <= i) != before || (!grow && std::isfinite(maximumOf(*list[k])) != bounded)) continue;
                        const float room = std::max(0.0f, grow ? maximumOf(*list[k]) - lengths_[k] : lengths_[k] - minimumOf(*list[k]));
                        const float amount = std::min(remaining, room);
                        lengths_[k] += grow ? amount : -amount;
                        remaining -= amount;
                    }
            };
            transfer(forward, true);
            transfer(!forward, false);
            for (std::size_t k = 0; k < list.size(); ++k)
                list[k]->setStretch(std::max(1.0f, lengths_[k]));
            event.handled = true;
        }
        if (const int handle = handleAt(event.position); handle != hoveredHandle_) {
            hoveredHandle_ = handle;
            invalidatePaint();
        }
        break;
    }
    case MouseEventType::Release:
        if (dragging_ >= 0) {
            dragging_ = -1;
            event.handled = true;
            invalidatePaint();
        }
        break;
    case MouseEventType::Wheel:
        break;
    }
}

namespace {

// What a widget holds, when it only holds that (its one child that shows, about as long along `orientation`: a dock
// area around its split), and so on; a splitter, as it is.
Widget* heldBy(Widget* widget, Orientation orientation) {
    const auto along = [orientation](const Widget& w) { return orientation == Orientation::Horizontal ? w.size().width : w.size().height; };
    while (!dynamic_cast<Splitter*>(widget)) {
        // Even with its tab bar hidden, a dock stack is one pane. The
        // splitters inside its content belong to the panel, not the dock tree.
        if (dynamic_cast<DockTabs*>(widget)) return widget;
        Widget* only = nullptr;
        for (const auto& child : widget->children()) {
            if (!child->visible())
                continue;
            if (only)
                return widget;
            only = child.get();
        }
        if (!only || along(*only) < along(*widget) - 32)
            return widget;
        widget = only;
    }
    return widget;
}

} // namespace

std::vector<std::pair<Splitter*, std::size_t>> Splitter::sideOf(std::size_t index, bool beforeHandle) {
    std::vector<std::pair<Splitter*, std::size_t>> side{{this, index}};
    Widget* pane = heldBy(panes()[index], orientation_);
    while (auto* inner = dynamic_cast<Splitter*>(pane)) {
        const auto list = inner->panes();
        if (inner->orientation_ != orientation_ || list.empty() || inner->lengths_.size() != list.size())
            break;
        const std::size_t k = beforeHandle ? list.size() - 1 : 0;
        side.emplace_back(inner, k);
        pane = heldBy(list[k], orientation_);
    }
    return side;
}

void Splitter::shareEqually(std::size_t handle) {
    const auto list = panes();
    if (handle + 1 >= list.size() || handle + 1 >= lengths_.size())
        return;
    const auto [a, i] = sideOf(handle, true).back();
    const auto [b, k] = sideOf(handle + 1, false).back();
    const float both = a->lengths_[i] + b->lengths_[k];
    if (both <= 0)
        return;
    sharing_ = Sharing{list[handle], list[handle + 1], a->lengths_[i] / both};
    shared_.set(0);
    shared_.animateTo(scheduler(), 1.0f, context() ? Duration(context()->theme.motion.normal) : Duration(std::chrono::milliseconds(200)),
                      Easing::InOutCubic);
    shareStepped();
}

void Splitter::shareStepped() {
    if (!sharing_)
        return;
    // the two panes still side by side (none removed between them meanwhile)
    const auto list = panes();
    const auto at = std::find(list.begin(), list.end(), sharing_->first);
    if (at == list.end() || at + 1 == list.end() || at[1] != sharing_->second || lengths_.size() != list.size()) {
        sharing_.reset();
        shared_.set(0);
        return;
    }
    const auto i = static_cast<std::size_t>(at - list.begin());
    // the two panes by the handle, in nested splitters maybe: what one gains the other loses, and so do the panes of
    // the splitters they are in, the others keeping their lengths
    const auto before = sideOf(i, true);
    const auto after = sideOf(i + 1, false);
    const auto [a, ai] = before.back();
    const auto [b, bi] = after.back();
    const float both = a->lengths_[ai] + b->lengths_[bi];
    const float share = sharing_->from + (0.5f - sharing_->from) * shared_.value();
    const float low = std::max(a->minimumOf(*a->panes()[ai]), both - b->maximumOf(*b->panes()[bi]));
    const float high = std::min(a->maximumOf(*a->panes()[ai]), both - b->minimumOf(*b->panes()[bi]));
    const float wanted = std::clamp(both * share, low, std::max(low, high));
    const float delta = wanted - a->lengths_[ai];
    for (const auto& [splitter, index] : before)
        splitter->lengths_[index] += delta;
    for (const auto& [splitter, index] : after)
        splitter->lengths_[index] -= delta;
    // the stretches become the lengths: the proportions stay when the splitters are resized
    const auto settle = [](Splitter& splitter) {
        const auto panes = splitter.panes();
        for (std::size_t p = 0; p < panes.size(); ++p)
            panes[p]->setStretch(std::max(1.0f, splitter.lengths_[p]));
    };
    settle(*this);
    for (std::size_t n = 1; n < before.size(); ++n)
        settle(*before[n].first);
    for (std::size_t n = 1; n < after.size(); ++n)
        settle(*after[n].first);
    if (!shared_.running())
        sharing_.reset();
}

void Splitter::onHoverChanged(bool hovered) {
    if (!hovered && hoveredHandle_ >= 0) {
        hoveredHandle_ = -1;
        invalidatePaint();
    }
}

} // namespace glw
