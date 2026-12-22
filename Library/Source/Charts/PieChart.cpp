// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Charts/PieChart.hpp>

#include <GLWidgets/Charts/ChartAxis.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <functional>
#include <cmath>

namespace glw {

namespace {

constexpr float pi = 3.14159265358979f;
constexpr float turn = 2 * pi;
constexpr float popOut = 7;             // how far the slice under the mouse comes out, dips (rings: less)
constexpr int mostRings = 6;
constexpr char between = '\x1f';        // between the labels of a key
constexpr const char* arrow = " \xE2\x80\xBA ";     // " › ": between the labels of a path shown
constexpr const char* othersPart = "\x1e";              // the others' slice in a key

// What a slice is called in a key: its label, or its place when it has none.
std::string part(const PieSlice& slice, std::size_t index) {
    if (!slice.id.empty()) return "\x1d" + slice.id;
    return slice.label.source.empty() ? "#" + std::to_string(index) : slice.label.source;
}

} // namespace

double PieSlice::total() const {
    if (children.empty())
        return std::max(0.0, value);
    double sum = 0;
    for (const PieSlice& child : children)
        sum += child.total();
    return sum;
}

PieChart::PieChart() : PieChart(Props{}) {}

PieChart::PieChart(Props props)
    : props_(std::move(props)), progress_([this] { invalidatePaint(); }), zoom_([this] { invalidatePaint(); }) {
    setTitle(props_.title);
    setFocusable(true);
    progress_.set(1);
    zoom_.set(1);
}

PieChart::~PieChart() = default;

// ---- its slices ----

const std::vector<PieSlice>* PieChart::partsOf(std::span<const std::size_t> path) const {
    const std::vector<PieSlice>* parts = &slices_;
    for (std::size_t i : path) {
        if (i >= parts->size())
            return nullptr;
        parts = &(*parts)[i].children;
    }
    return parts;
}

std::string PieChart::keyOf(std::span<const std::size_t> path) const {
    std::string key;
    const std::vector<PieSlice>* parts = &slices_;
    for (std::size_t i : path) {
        key += between;
        if (i >= parts->size()) {
            key += othersPart;      // the others' slice (it has no parts)
            break;
        }
        key += part((*parts)[i], i);
        parts = &(*parts)[i].children;
    }
    return key;
}

void PieChart::build(Sector& group, const std::vector<PieSlice>& parts, const Sector* previous, float t) {
    // Most updates preserve sibling order. Match those directly, and index
    // only a group that was reordered or had children folded into Others.
    std::unordered_map<std::string, const Sector*> byName;
    const auto previousChild = [&](std::size_t i) -> const Sector* {
        if (!previous || previous->children.empty()) return nullptr;
        const auto& old = previous->children;
        if (i < old.size() && old[i].index == i) {
            const PieSlice& before = *old[i].slice;
            if (before.id == parts[i].id && (!before.id.empty() || before.label.source == parts[i].label.source))
                return &old[i];
        }
        if (byName.empty()) {
            const auto index = [&](const Sector& s) { byName.emplace(part(*s.slice, s.index), &s); };
            for (const auto& s : old) {
                if (s.index == othersIndex) {
                    for (const auto& folded : s.children) index(folded);
                } else {
                    index(s);
                }
            }
        }
        const auto it = byName.find(part(parts[i], i));
        return it == byName.end() ? nullptr : it->second;
    };
    auto& children = group.children;
    children.reserve(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const PieSlice& slice = parts[i];
        Sector& child = children.emplace_back();
        child.slice = &slice;
        child.index = i;
        const auto* old = previousChild(i);
        if (slice.children.empty()) {
            child.after = std::max(0.0, slice.value);
            if (old && old->children.empty()) child.before = old->value(t);
        } else {
            build(child, slice.children, old, t);
        }
        group.before += child.before;
        group.after += child.after;
        group.levels = std::max(group.levels, child.levels + 1);
    }
    // Rank by unhidden totals only when the data changes. Preserve sibling
    // order and keep the original children for the next transition.
    if (!props_.top || parts.size() <= 1 || props_.top >= parts.size() - 1)
        return;
    std::vector<std::size_t> rank;
    rank.reserve(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i)
        rank.push_back(i);
    std::partial_sort(rank.begin(), rank.begin() + static_cast<std::ptrdiff_t>(props_.top), rank.end(),
                      [&](auto a, auto b) {
                          return children[a].after == children[b].after ? a < b : children[a].after > children[b].after;
                      });
    std::vector<bool> keep(parts.size());
    for (std::size_t i = 0; i < props_.top; ++i)
        keep[rank[i]] = true;
    Sector others;
    others.slice = &others_;
    others.index = othersIndex;
    others.children.reserve(parts.size() - props_.top);
    std::vector<Sector> visible;
    visible.reserve(props_.top + 1);
    for (auto& child : children) {
        if (keep[child.index]) {
            visible.push_back(std::move(child));
        } else {
            others.before += child.before;
            others.after += child.after;
            others.children.push_back(std::move(child));
        }
    }
    visible.push_back(std::move(others));
    children = std::move(visible);
}

Color PieChart::sectorColor(const Sector& sector, Color parent, bool firstRing) const {
    if (sector.index == othersIndex) return style().text;
    const auto& slice = *sector.slice;
    if (slice.color) return *slice.color;
    if (slice.themeColorIndex) return seriesColor(*slice.themeColorIndex);
    if (firstRing) return seriesColor(sector.index);
    return mix(parent, Color{1, 1, 1, parent.a}, 0.12f + 0.08f * static_cast<float>(sector.index % 3));
}

PieChart::View PieChart::focusedView(float t) const {
    View view{&layout_, 0, {}};
    for (auto index : focus_) {
        // A focused branch can move into Others when values or top change.
        const auto find = [&](const Sector& group) -> const Sector* {
            for (const auto& child : group.children) {
                if (child.index == index || child.index == othersIndex) return &child;
                view.start += child.value(t);
            }
            return nullptr;
        };
        auto* child = find(*view.node);
        if (child && child->index == othersIndex) child = find(*child);
        if (!child) return {nullptr, 0, {}};
        view.color = sectorColor(*child, view.color, view.node == &layout_);
        view.node = child;
    }
    return view;
}

void PieChart::applyHidden(Sector& group, const std::string& prefix, bool hidden) {
    group.after = 0;
    for (auto& child : group.children) {
        const bool merged = child.index == othersIndex;
        const auto key = hidden ? std::string{} : prefix + between + (merged ? othersPart : part(*child.slice, child.index));
        if (hidden || hidden_.contains(key)) {
            child.after = 0;
            if (!child.children.empty()) applyHidden(child, {}, true);
        } else if (!child.children.empty()) {
            // A merged group's children retain their original identities.
            const auto& parent = merged ? prefix : key;
            const auto start = parent + between;
            const auto it = hidden_.lower_bound(start);
            if (it != hidden_.end() && it->starts_with(start)) applyHidden(child, parent, false);
        }
        group.after += child.after;
    }
}

void PieChart::eased() {
    // Posted updates can arrive before the scheduler advances the animation.
    Sector next;
    others_.label = props_.others;
    build(next, slices_, &layout_, progress_.sample());
    if (!hidden_.empty()) applyHidden(next, {}, false);
    layout_ = std::move(next);
    progress_.set(0);
    progress_.animateTo(scheduler(), 1, transition());
    invalidatePaint();
}

void PieChart::setSlices(std::vector<PieSlice> slices) {
    const auto* old = &slices_;
    const auto* next = &slices;
    std::size_t valid = 0;
    for (auto& index : focus_) {
        const auto& id = (*old)[index].id;
        old = &(*old)[index].children;
        if (!id.empty()) {
            const auto found = std::ranges::find(*next, id, &PieSlice::id);
            if (found == next->end()) break;
            index = static_cast<std::size_t>(found - next->begin());
        }
        if (index >= next->size() || (*next)[index].children.empty()) break;
        next = &(*next)[index].children;
        ++valid;
    }
    // Keep the previous slices alive until eased() has matched their sectors.
    slices_.swap(slices);
    if (valid != focus_.size()) resetLegendScroll();
    focus_.resize(valid);
    eased();
}

void PieChart::setValue(std::size_t index, double value) {
    if (index >= slices_.size() || slices_[index].value == value)
        return;
    slices_[index].value = value;
    eased();
}

void PieChart::setSliceVisible(std::size_t index, bool visible) {
    const std::vector<PieSlice>* parts = partsOf(focus_);
    if (!parts || (index >= parts->size() && index != othersIndex) || sliceVisible(index) == visible)
        return;
    if (index == othersIndex) {
        const auto* group = focusedView(progress_.value()).node;
        if (!group || group->children.empty() || group->children.back().index != othersIndex) return;
    }
    std::vector<std::size_t> path = focus_;
    path.push_back(index);
    if (visible)
        hidden_.erase(keyOf(path));
    else
        hidden_.insert(keyOf(path));
    eased();
}

bool PieChart::sliceVisible(std::size_t index) const {
    std::vector<std::size_t> path = focus_;
    path.push_back(index);
    return !hidden_.contains(keyOf(path));
}

double PieChart::shownValue(std::size_t index) const {
    const float t = progress_.value();
    if (const auto* group = focusedView(t).node)
        for (const Sector& child : group->children)
            if (child.index == index) return child.value(t);
    return 0;
}

void PieChart::setHole(float hole) {
    props_.hole = hole;
    invalidatePaint();
}

void PieChart::setStartAngle(float degrees) {
    props_.startAngle = degrees;
    invalidatePaint();
}

void PieChart::setTop(std::size_t top) {
    if (props_.top == top) return;
    props_.top = top;
    resetLegendScroll();
    eased();
}

void PieChart::setRings(int rings) {
    props_.rings = std::max(0, rings);
    invalidatePaint();
}

void PieChart::setFormatter(std::function<std::string(double)> format) {
    format_ = std::move(format);
    invalidatePaint();
}

std::string PieChart::format(double value) const {
    if (format_)
        return format_(value);
    const int decimals = value == std::floor(value) ? 0 : std::abs(value) < 10 ? 2 : 1;
    return formatNumber(value, decimals);
}

std::string PieChart::pathText(std::span<const std::size_t> path) const {
    // from the slice zoomed into down to it
    std::string text;
    const std::vector<PieSlice>* parts = &slices_;
    for (std::size_t depth = 0; depth < path.size(); ++depth) {
        if (path[depth] >= parts->size()) {
            // the others' slice
            if (!text.empty())
                text += arrow;
            text += translate(props_.others);
            break;
        }
        const PieSlice& slice = (*parts)[path[depth]];
        if (depth >= focus_.size() || depth + 1 == path.size()) {
            if (!text.empty())
                text += arrow;
            text += translate(slice.label);
        }
        parts = &slice.children;
    }
    return text;
}

// ---- zooming ----

void PieChart::setFocus(std::vector<std::size_t> path) {
    const std::vector<PieSlice>* parts = partsOf(path);
    if (!parts || parts->empty() || path == focus_)
        return;
    // from what shows now
    fromLow_ = lastLow_;
    fromHigh_ = lastHigh_;
    levelMotion_.redirect(zoom_.value(), focus_.size(), path.size());
    fromDepth_ = lastDepth_;
    fromRings_ = lastRings_;
    focus_ = std::move(path);
    resetLegendScroll();
    // the slice under the mouse back in its place: it is somewhere else now
    if (hovered_)
        if (const auto found = out_.find(*hovered_); found != out_.end())
            found->second->animateTo(scheduler(), 0, transition(true));
    hovered_.reset();
    zoom_.set(0);
    zoom_.animateTo(scheduler(), 1, std::min(transition() * 2, Duration(std::chrono::milliseconds(300))), Easing::InOutCubic);
    invalidatePaint();
}

bool PieChart::zoomOut() {
    if (focus_.empty())
        return false;
    std::vector<std::size_t> up = focus_;
    up.pop_back();
    setFocus(std::move(up));
    return true;
}

bool PieChart::zoomOutFromInput() {
    if (!zoomOut()) return false;
    if (onDrillChanged_) onDrillChanged_(focus_);
    return true;
}

// ---- painting ----

void PieChart::paint(PaintContext& context) {
    const Rect area = paintFrame(context);
    paint::Painter& p = context.painter;
    const ChartStyle& s = style();
    painted_.clear();
    shown_.clear();
    const float t = progress_.value();
    const double total = layout_.value(t);
    // the first time it shows with something to show: its slices come in (Chart::beginEntrance), the first way (flat)
    // around into place
    if (total > 0)
        beginEntrance();
    const bool coming = entering();
    liftPiece(hovered_, mouse_);
    const bool lifts = lifting();
    float swept = 1;
    if (coming && entranceWay() == 0 && !spatialEntrance()) {
        const float x = std::min(1.0f, entranceProgress() / 0.75f);
        swept = x < 0.5f ? 4 * x * x * x : 1 - std::pow(-2 * x + 2, 3.0f) / 2;
    }
    center_ = area.center();
    radius_ = std::max(0.0f, std::min(area.width, area.height) / 2 - popOut - 2);
    inner_ = radius_ * std::clamp(props_.hole, 0.0f, 0.95f);
    if (radius_ < 8)
        return;

    // the view: the part of the turn of the slice zoomed into, its parts in the first ring; eased there
    const auto view = focusedView(t);
    const Sector* focused = view.node ? view.node : &layout_;
    const double whole = focused->value(t);
    const double toLow = total > 0 ? view.start / total : 0;
    const double toHigh = total > 0 ? (view.start + whole) / total : 1;
    const float toRings = static_cast<float>(props_.rings > 0 ? props_.rings : std::clamp(focused->levels, 1, mostRings));
    const float z = zoom_.value();
    const float levelLift = solidPieces() ? levelMotion_.amount(z) : 0;
    const double low = fromLow_ + (toLow - fromLow_) * z, high = fromHigh_ + (toHigh - fromHigh_) * z;
    const float depth = fromDepth_ + (static_cast<float>(focus_.size()) - fromDepth_) * z;
    const float rings = fromRings_ + (toRings - fromRings_) * z;
    lastLow_ = low;
    lastHigh_ = high;
    lastDepth_ = depth;
    lastRings_ = rings;
    if (total <= 0 || high - low <= 1e-12) {
        p.fillArc(center_, inner_, radius_, 0, turn, 0, s.grid);
        return;
    }

    const float thickness = (radius_ - inner_) / std::max(rings, 1.0f);
    const float start = props_.startAngle * pi / 180;
    const float full = turn * swept;
    const auto angleOf = [&](double f) { return start + static_cast<float>((std::clamp(f, low, high) - low) / (high - low)) * full; };
    // A descendant cannot occupy more angle than its parent. Cull whole
    // branches before allocating paths, looking up colors or generating arcs.
    constexpr float minimumSweep = 1e-3f;
    std::vector<std::size_t> path;
    const auto collect = [&](auto& self, const Sector& group, double startValue, Color parent) -> void {
        const int level = static_cast<int>(path.size());
        const float ring = static_cast<float>(level) - depth;
        if (ring >= rings - 0.001f)
            return;
        for (const auto& child : group.children) {
            const double value = child.value(t);
            const double begin = startValue;
            const double from = begin / total;
            startValue += value;
            if (from >= high) break;
            const double to = startValue / total;
            if (value <= 0 || to <= low || angleOf(to) - angleOf(from) < minimumSweep)
                continue;
            path.push_back(child.index);
            const Color color = sectorColor(child, parent, level == 0);
            const bool merged = child.index == othersIndex;
            if (ring + 1 > 0.001f)
                painted_.push_back({child.slice, keyOf(path), path, level, value, from, to, color, merged ? child.children.size() : 0});
            if (!merged && !child.children.empty())
                self(self, child, begin, color);
            path.pop_back();
        }
    };
    if (z >= 1 && view.node) {
        path = focus_;
        collect(collect, *focused, view.start, view.color);
    } else {
        collect(collect, layout_, 0, {});
    }
    const float out = popOut * (rings > 1.5f ? 0.6f : 1.0f);
    const float gap = s.gap / 2;
    // rings further apart than a slice comes out under the mouse (along its middle: a wide one's far side comes in as
    // much), so that it never goes into the next ring, nor into the one before it
    const float ringGap = std::max(gap, (out + s.gap) / 2);
    const bool settled = !coming && zoom_.value() >= 1;
    // its slices raised as the style's bars are (paintArc)
    // each slice; the one lifted (or coming down) over the others, after them: leaning, its raised side is not under its
    // neighbours
    const auto paintSlice = [&](std::size_t k) {
        const Item& item = painted_[k];
        const float ring = static_cast<float>(item.depth) - depth;      // 0: the first ring out of the hole
        if (item.value <= 0 || ring + 1 <= 0.001f || ring >= rings - 0.001f)
            return;
        float r0 = std::max(inner_, inner_ + ring * thickness), r1 = inner_ + (ring + 1) * thickness;
        // rings a gap apart too
        if (ring > 0.01f)
            r0 += ringGap;
        if (ring + 1 < rings - 0.01f)
            r1 -= ringGap;
        const float a0 = angleOf(item.from);
        float sweep = angleOf(item.to) - a0;
        // If the entire remainder is below the same cutoff as its slices,
        // close the ring for both painting and hit testing.
        if (full == turn && turn - sweep < minimumSweep)
            sweep = turn;
        if (r1 - r0 < 0.5f)
            return;
        const float middle = a0 + sweep / 2;
        const Point direction{std::cos(middle), std::sin(middle)};
        const auto moved = out_.find(item.key);
        const Point at = center_ + direction * (moved != out_.end() ? moved->second->value() * out : 0.0f);
        const bool raised = hovered_ == item.key;
        Color color = item.color;
        if (raised)
            color = mix(color, Color{1, 1, 1, color.a}, 0.10f);
        // (higher under the mouse); coming in, one after another around (flat, the first way sweeps around instead)
        const paint::Painter::Mark mark = coming || lifts || levelLift != 0 ? p.markHere() : paint::Painter::Mark{};
        paintArc(p, at, r0, r1, a0, sweep, gap, color, raised ? 1.6f : 1.0f);
        shown_.push_back({k, r0, r1, a0, sweep, at});
        // its share of what shows in it, where it fits
        if (props_.shares && settled && whole > 0) {
            const double share = item.value / whole;
            const std::string text = formatNumber(share * 100, share < 0.1 ? 1 : 0) + "%";
            const Size size = textSize(text);
            const float r = r0 > 0.5f ? (r0 + r1) / 2 : r1 * 0.64f;
            if (r * sweep > size.width + 8 && r1 - r0 > size.height + 6)
                drawText(context, text, at + direction * r, textOn(color), 0, {0.5f, 0.5f});
        }
        if (lifts) {
            // (leaning where the mouse is on it, as far as the slice is long around its ring)
            const Point middlePoint = at + direction * ((r0 + r1) / 2);
            const float extent = std::max(r1 - r0, std::min(r1 * sweep, 2 * r1));
            placeLifted(p, mark, pieceLift(item.key), {middlePoint.x - extent / 2, middlePoint.y - extent / 2, extent, extent},
                        piecePress(item.key));
        }
        if (levelLift != 0)
            tiltLevelPiece(p, mark, at + direction * ((r0 + r1) / 2), {-direction.y, direction.x}, levelLift);
        if (coming && (entranceWay() != 0 || spatialEntrance())) {
            const float order = static_cast<float>(((item.from + item.to) / 2 - low) / (high - low));
            // (as large as the slice is, about: how far it comes from)
            const Point middlePoint = at + direction * ((r0 + r1) / 2);
            const float extent = std::max(r1 - r0, std::min(r1 * sweep, 2 * r1));
            const Rect bounds{middlePoint.x - extent / 2, middlePoint.y - extent / 2, extent, extent};
            placeArriving(p, mark, pieceArrival(order, std::hash<std::string>{}(item.key)), bounds, at + direction * r0, direction);
        }
        };
    std::vector<std::size_t> over;
    for (std::size_t k = 0; k < painted_.size(); ++k) {
        if (lifts && pieceLift(painted_[k].key) > 0)
            over.push_back(k);
        else
            paintSlice(k);
    }
    std::sort(over.begin(), over.end(), [&](std::size_t a, std::size_t b) { return pieceLift(painted_[a].key) < pieceLift(painted_[b].key); });
    for (const std::size_t k : over)
        paintSlice(k);
    // the hole: the total of what shows (or the slice zoomed into's), or the value of the slice under the mouse
    const Item* under = nullptr;
    for (const Item& item : painted_)
        if (hovered_ && item.key == *hovered_)
            under = &item;
    if (inner_ > 28) {
        const std::string value = format(under ? under->value : whole);
        const std::string label = under      ? translate(under->slice->label)
                                  : focused->slice ? translate(focused->slice->label)
                                            : translate(props_.totalLabel);
        const float big = std::min(inner_ * 0.42f, s.titleSize * 1.6f);
        const float valueHeight = textSize(value, big).height;
        const float labelHeight = label.empty() ? 0.0f : textSize(label).height;
        const float top = center_.y - (valueHeight + labelHeight) / 2;
        if (textSize(value, big).width < inner_ * 1.8f)
            drawText(context, value, {center_.x, top}, s.title, big, {0.5f, 0});
        if (!label.empty() && textSize(label).width < inner_ * 1.8f)
            drawText(context, label, {center_.x, top + valueHeight}, s.text, 0, {0.5f, 0});
    }
    if (under && mouse_) {
        const ToolTipRow row{under->color, format(under->value), whole > 0 ? formatNumber(under->value / whole * 100, 1) + "%" : std::string()};
        std::string title = pathText(under->path);
        if (under->merged > 0)
            title += " (" + std::to_string(under->merged) + ")";
        paintToolTip(context, *mouse_, title, std::span(&row, 1));
    }
}

// ---- the mouse ----

std::optional<std::vector<std::size_t>> PieChart::nodeAt(Point at) const {
    for (std::size_t i = shown_.size(); i-- > 0;) {
        const Shown& s = shown_[i];
        const Point d = at - s.center;
        const float r = std::sqrt(d.x * d.x + d.y * d.y);
        if (r < s.inner || r > s.outer)
            continue;
        float a = std::fmod(std::atan2(d.y, d.x) - s.start, turn);
        if (a < 0)
            a += turn;
        if (a <= s.sweep && s.item < painted_.size())
            return painted_[s.item].path;
    }
    return std::nullopt;
}

std::optional<std::size_t> PieChart::sliceAt(Point at) const {
    const auto path = nodeAt(at);
    if (!path || path->size() <= focus_.size() || !std::equal(focus_.begin(), focus_.end(), path->begin()))
        return std::nullopt;
    return (*path)[focus_.size()];
}

void PieChart::onMouse(MouseEvent& event) {
    if (legendMouse(event))
        return;
    const Point at = event.position;
    switch (event.type) {
    case MouseEventType::Move: {
        mouse_ = at;
        std::optional<std::string> over;
        if (const auto path = nodeAt(at))
            over = keyOf(*path);
        if (over != hovered_) {
            if (hovered_)
                if (const auto found = out_.find(*hovered_); found != out_.end())
                    found->second->animateTo(scheduler(), 0, transition(true));
            if (over) {
                auto& moved = out_[*over];
                if (!moved)
                    moved = std::make_unique<Animation>([this] { invalidatePaint(); });
                moved->animateTo(scheduler(), 1, transition(true));
            }
            hovered_ = over;
        }
        invalidatePaint();
        return;
    }
    case MouseEventType::Press: {
        focus();
        if (event.button == platform::MouseButton::Right || event.button == platform::MouseButton::Back) {
            event.handled = zoomOutFromInput();
            return;
        }
        if (event.button != platform::MouseButton::Left)
            return;
        const Point d = at - center_;
        if (std::sqrt(d.x * d.x + d.y * d.y) < inner_) {
            // the hole: back up
            event.handled = zoomOutFromInput();
            return;
        }
        if (const auto path = nodeAt(at)) {
            const std::vector<PieSlice>* parts = partsOf(*path);
            if (parts && !parts->empty()) {
                setFocus(*path);
                if (onDrillChanged_) onDrillChanged_(focus_);
            } else if (onSliceClicked_)
                onSliceClicked_(*path);
            event.handled = true;
        }
        return;
    }
    case MouseEventType::Wheel:
    case MouseEventType::Release:
        return;
    }
}

void PieChart::onKey(KeyEvent& event) {
    if (event.pressed && (event.key == platform::Key::Backspace || event.key == platform::Key::Escape) && zoomOutFromInput())
        event.handled = true;
}

void PieChart::onHoverChanged(bool hovered) {
    if (hovered)
        return;
    if (hovered_)
        if (const auto found = out_.find(*hovered_); found != out_.end())
            found->second->animateTo(scheduler(), 0, transition(true));
    hovered_.reset();
    mouse_.reset();
    invalidatePaint();
}

std::vector<Chart::LegendItem> PieChart::legendItems() const {
    // the parts of the slice zoomed into that show (the top ones and the others' slice), and those hidden
    std::vector<LegendItem> items;
    legendKeys_.clear();
    const auto view = focusedView(progress_.value());
    if (!view.node) return items;
    const auto parent = keyOf(focus_);
    items.reserve(view.node->children.size());
    for (const auto& child : view.node->children) {
        const bool merged = child.index == othersIndex;
        auto& key = legendKeys_.emplace_back(parent + between + (merged ? othersPart : part(*child.slice, child.index)));
        auto label = translate(child.slice->label);
        if (merged) label += " (" + std::to_string(child.children.size()) + ")";
        items.push_back({std::move(label), sectorColor(child, view.color, focus_.empty()), !hidden_.contains(key)});
    }
    return items;
}

void PieChart::legendItemClicked(std::size_t index) {
    if (index >= legendKeys_.size())
        return;
    const std::string key = legendKeys_[index];
    if (hidden_.contains(key))
        hidden_.erase(key);
    else
        hidden_.insert(key);
    eased();
}

} // namespace glw
