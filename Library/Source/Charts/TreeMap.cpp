// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Charts/TreeMap.hpp>

#include <GLWidgets/Charts/ChartAxis.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <functional>
#include <cmath>
#include <limits>
#include <numeric>

namespace glw {

namespace {

constexpr float inset = 3;                      // a parent's children in from its sides
constexpr const char* separator = " \xE2\x80\xBA ";     // " › ": between the names of a path
constexpr const char* arrow = "\xE2\x80\xBA";           // ... along the top, a little apart from them
constexpr float crumbGap = 5;
constexpr auto minimumDataTransition = std::chrono::milliseconds(140);

// The rectangles of `values` (largest first, none 0) filling `area`, squarified: rows along its shorter side, each as
// long as keeps the worst of its tiles' aspects falling.
std::vector<Rect> squarify(std::span<const double> values, Rect area,
                           std::vector<std::pair<std::size_t, bool>>& rows) {
    std::vector<Rect> out(values.size(), Rect{area.x, area.y, 0, 0});
    const double total = std::accumulate(values.begin(), values.end(), 0.0);
    if (!(total > 0) || area.empty())
        return out;
    const double scale = static_cast<double>(area.width) * area.height / total;
    double fx = area.x, fy = area.y, fw = area.width, fh = area.height;
    std::size_t i = 0;
    const bool reuse = !rows.empty();
    std::size_t row = 0;
    while (i < values.size()) {
        const bool vertical = reuse ? rows[row].second : fw >= fh;
        const double side = vertical ? fh : fw;
        if (side <= 0)
            break;
        // the worst aspect of a row of `sum` with its largest `most` and smallest `least`, along `side`
        const auto worst = [&](double sum, double most, double least) {
            return std::max(side * side * most / (sum * sum), sum * sum / (side * side * least));
        };
        std::size_t j = i;
        double sum = 0, aspect = std::numeric_limits<double>::infinity();
        const auto end = reuse ? rows[row].first : values.size();
        while (j < end) {
            const double next = sum + values[j] * scale;
            const double w = worst(next, values[i] * scale, values[j] * scale);
            if (!reuse && j > i && w > aspect)
                break;
            aspect = w;
            sum = next;
            ++j;
        }
        if (!reuse) rows.emplace_back(j, vertical);
        ++row;
        // the row: across the shorter side, as thick as its area takes
        const double thickness = sum / side;
        double along = 0;
        for (std::size_t k = i; k < j; ++k) {
            const double length = values[k] * scale / thickness;
            if (vertical)
                out[k] = {static_cast<float>(fx), static_cast<float>(fy + along), static_cast<float>(thickness), static_cast<float>(length)};
            else
                out[k] = {static_cast<float>(fx + along), static_cast<float>(fy), static_cast<float>(length), static_cast<float>(thickness)};
            along += length;
        }
        if (vertical) {
            fx += thickness;
            fw -= thickness;
        } else {
            fy += thickness;
            fh -= thickness;
        }
        i = j;
    }
    return out;
}

Rect between(Rect a, Rect b, float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.width + (b.width - a.width) * t, a.height + (b.height - a.height) * t};
}

} // namespace

double TreeMapNode::total() const {
    if (children.empty())
        return std::max(0.0, value);
    double sum = 0;
    for (const TreeMapNode& child : children)
        sum += child.total();
    return sum;
}

TreeMap::TreeMap() : TreeMap(Props{}) {}

TreeMap::TreeMap(Props props) : props_(std::move(props)), progress_([this] { invalidatePaint(); }) {
    setTitle(props_.title);
    setFocusable(true);
    progress_.set(1);
}

TreeMap::~TreeMap() = default;

void TreeMap::setRoot(TreeMapNode root) {
    root_ = std::move(root);
    dataChanged_ = true;
    // as far down the focus as the new data goes
    const auto oldDepth = focus_.size();
    std::size_t valid = 0;
    for (const TreeMapNode* node = &root_; valid < focus_.size() && focus_[valid] < node->children.size(); ++valid)
        node = &node->children[focus_[valid]];
    focus_.resize(valid);

    if (valid == oldDepth && motion_ == Motion::View && (restartMotion_ || progress_.running())) {
        // Keep the zoom's starting rectangles and clock while updating its destination.
        invalidateLayout();
        return;
    }
    changed(tiles_.empty() ? Motion::Immediate : Motion::Data, valid);
}

void TreeMap::setTop(std::size_t top) {
    if (props_.top == top) return;
    props_.top = top;
    changed(tiles_.empty() ? Motion::Immediate : Motion::Data, focus_.size());
}

void TreeMap::setDepth(int depth) {
    depth = std::max(1, depth);
    if (props_.depth == depth) return;
    props_.depth = depth;
    changed(tiles_.empty() ? Motion::Immediate : Motion::View, focus_.size());
}

void TreeMap::setFocus(std::vector<std::size_t> path) {
    if (!nodeOf(path) || path == focus_)
        return;
    const auto oldDepth = focus_.size();
    focus_ = std::move(path);
    changed(tiles_.empty() ? Motion::Immediate : Motion::View, oldDepth);
}

bool TreeMap::zoomOut() {
    if (focus_.empty())
        return false;
    auto parent = focus_;
    parent.pop_back();
    setFocus(std::move(parent));
    return true;
}

void TreeMap::setFormatter(std::function<std::string(double)> format) {
    format_ = std::move(format);
    invalidatePaint();
}

std::string TreeMap::format(double value) const {
    if (format_)
        return format_(value);
    return formatNumber(value, value == std::floor(value) ? 0 : 1);
}

float TreeMap::headerHeight() const {
    return textSize("Ag").height + 8;
}

const TreeMapNode* TreeMap::nodeOf(std::span<const std::size_t> path) const {
    const TreeMapNode* node = &root_;
    for (std::size_t i : path) {
        if (i >= node->children.size())
            return nullptr;
        node = &node->children[i];
    }
    return node;
}

void TreeMap::changed(Motion motion, std::size_t oldDepth) {
    if (motion == Motion::View)
        levelMotion_.redirect(restartMotion_ ? 0.0f : progress_.value(), oldDepth, focus_.size());
    else
        levelMotion_ = {};
    motion_ = motion;
    restartMotion_ = true;
    invalidateLayout();
}

void TreeMap::invalidateLayout() {
    stale_ = true;
    hovered_.reset();
    invalidatePaint();
}

Rect TreeMap::startRect(const Tile& tile) const {
    if (const auto from = from_.find(tile.key); from != from_.end())
        return from->second;
    // Live tiles appear at a readable size even if a new target arrives before they finish growing.
    const float scale = fastDataMotion_ ? 0.85f : 0.0f;
    const Point c = tile.rect.center();
    const float width = tile.rect.width * scale, height = tile.rect.height * scale;
    return {c.x - width / 2, c.y - height / 2, width, height};
}

Rect TreeMap::shownRect(const Tile& tile) const {
    const float t = progress_.value();
    return t < 1 ? between(startRect(tile), tile.rect, t) : tile.rect;
}

void TreeMap::layOut(const TreeMapNode& node, std::vector<std::size_t>& path, const std::string& key, Rect area, int level,
                     Color color, const Packings& previous) {
    // Keep the strip boundaries and axes of a live group. Sorting random
    // values every frame would send all the tiles through the plot's center.
    auto& packing = packings_[key];
    packing = {};
    auto& order = packing.order;
    std::vector<double> totals(node.children.size());
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        totals[i] = node.children[i].total();
        if (totals[i] > 0)
            order.push_back(i);
    }
    // Aggregate only in the drawing. Real paths, totals and programmatic focus stay intact.
    const TreeMapNode* aggregate = nullptr;
    if (props_.top && order.size() > 1 && props_.top < order.size() - 1) {
        const auto split = order.begin() + static_cast<std::ptrdiff_t>(props_.top);
        std::partial_sort(order.begin(), split, order.end(), [&](auto a, auto b) {
            return totals[a] == totals[b] ? a < b : totals[a] > totals[b];
        });
        double sum = 0;
        for (auto it = split; it != order.end(); ++it) {
            sum += totals[*it];
            totals[*it] = 0;
        }
        order.resize(props_.top);
        order.push_back(totals.size());
        totals.push_back(sum);
        aggregate = &others_.emplace_back(TreeMapNode{props_.others, sum, style().text, {}});
    }
    const auto old = previous.find(key);
    if (old != previous.end() && old->second.order.size() == order.size() && !old->second.rows.empty() &&
        old->second.rows.back().first == order.size() &&
        std::ranges::all_of(old->second.order, [&](auto i) { return i < totals.size() && totals[i] > 0; })) {
        packing = old->second;
    } else {
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return totals[a] > totals[b]; });
    }
    std::vector<double> values;
    for (std::size_t i : order)
        values.push_back(totals[i]);
    const double parentTotal = std::accumulate(values.begin(), values.end(), 0.0);
    const std::vector<Rect> rects = squarify(values, area, packing.rows);
    const ChartStyle& s = style();
    const float header = headerHeight();
    for (std::size_t k = 0; k < order.size(); ++k) {
        const std::size_t index = order[k];
        const bool merged = index == node.children.size();
        const TreeMapNode& child = merged ? *aggregate : node.children[index];
        // a gap between tiles: half of it on each side
        const Rect& r0 = rects[k];
        const float g = std::min({s.gap / 2, r0.width / 4, r0.height / 4});
        const Rect r{r0.x + g, r0.y + g, r0.width - 2 * g, r0.height - 2 * g};
        if (r.width < 1 || r.height < 1)
            continue;
        Color c;
        if (child.color) {
            c = *child.color;
        } else if (level == 0) {
            c = seriesColor(index);
        } else {
            // a shade of its parent's: lighter or darker by its place
            const float shade = (static_cast<float>(index % 4) - 1.5f) * 0.11f;
            c = shade >= 0 ? mix(color, Color{1, 1, 1, color.a}, shade) : mix(color, Color{0, 0, 0, color.a}, -shade);
        }
        std::string childKey = key;
        childKey += '\x1f';
        childKey += merged ? "\x1e" : child.label.source.empty() ? "#" + std::to_string(index) : translate(child.label);
        path.push_back(merged ? othersIndex : index);
        const bool parent = !child.children.empty() && level + 1 < props_.depth && r.width > 48 && r.height > header + 24;
        tiles_.push_back({childKey, path, r, c, level, parent, &child, totals[index], parentTotal});
        if (parent)
            layOut(child, path, childKey, {r.x + inset, r.y + header, r.width - 2 * inset, r.height - header - inset}, level + 1, c, previous);
        path.pop_back();
    }
}

void TreeMap::paint(PaintContext& context) {
    Rect area = paintFrame(context);
    paint::Painter& p = context.painter;
    const ChartStyle& s = style();
    const Palette& palette = context.ui.theme.palette;
    const bool rtl = rightToLeft();
    const float header = headerHeight();

    // the path to the node zoomed into, along the top: a way back to each node on it
    crumbs_.clear();
    if (!focus_.empty()) {
        float x = 0;
        const TreeMapNode* node = &root_;
        for (std::size_t depth = 0; depth <= focus_.size(); ++depth) {
            const bool home = node->label.source.empty();
            const std::string name = home ? std::string{} : translate(node->label);
            const Size size = home ? Size{s.fontSize, s.fontSize} : textSize(name);
            const Rect rect{rtl ? area.right() - x - size.width : area.x + x, area.y, size.width, header};
            const bool last = depth == focus_.size();
            const Color ink = last ? s.title : s.text;
            if (home) {
                // Draw the home mark without loading a system font for one missing glyph.
                const Point c = rect.center();
                const float r = size.width * 0.46f, w = r * 0.74f;
                const Point roof[] = {{c.x - r, c.y}, {c.x, c.y - r}, {c.x + r, c.y}};
                const Point walls[] = {{c.x - w, c.y}, {c.x - w, c.y + w}, {c.x + w, c.y + w}, {c.x + w, c.y}};
                p.drawPolyline(roof, 1.5f, ink);
                p.drawPolyline(walls, 1.5f, ink);
                p.drawLine(c, {c.x, c.y + w}, 1.5f, ink);
            } else {
                drawText(context, name, {rect.x, rect.y + header / 2}, ink, 0, {0, 0.5f});
            }
            if (!last) {
                crumbs_.push_back({rect.inflated(3), depth});
                // (a text's spaces at its ends are not measured: apart by hand)
                const Size sep = textSize(arrow);
                drawText(context, arrow, {rtl ? rect.x - crumbGap - sep.width : rect.right() + crumbGap, rect.y + header / 2}, s.text, 0, {0, 0.5f});
                x += size.width + sep.width + 2 * crumbGap;
                node = &node->children[focus_[depth]];
            }
        }
        area.y += header + 2;
        area.height = std::max(0.0f, area.height - header - 2);
    }

    // laid out again when it changed, or when its room did (at once then)
    if (stale_ || !(laidOutIn_ == area)) {
        const bool retarget = !stale_ || restartMotion_;
        Duration duration = restartMotion_ && motion_ != Motion::Immediate ? transition() * 2 : Duration::zero();
        bool fastData = false;
        if (dataChanged_) {
            if (const auto* clock = scheduler()) {
                const auto now = clock->now();
                if (retarget && motion_ == Motion::Data && lastDataLayout_ && now >= *lastDataLayout_) {
                    // Measure once per layout, so multiple mutations in one frame do not shorten the motion by themselves.
                    const Duration floor = std::min(duration, Duration(minimumDataTransition));
                    const Duration adjusted = std::clamp((now - *lastDataLayout_) * 9 / 10, floor, duration);
                    fastData = adjusted < duration;
                    duration = adjusted;
                }
                lastDataLayout_ = now;
            } else {
                lastDataLayout_.reset();
            }
        }
        if (levelMotion_.peak != 0)
            duration = std::min(duration, Duration(std::chrono::milliseconds(300)));
        if (duration > Duration::zero()) {
            // The scheduler has already stepped the old motion. Sample it here, after all updates for this frame.
            decltype(from_) shown;
            for (const Tile& t : tiles_)
                shown.emplace(t.key, shownRect(t));
            from_ = std::move(shown);
        }
        const TreeMapNode* node = nodeOf(focus_);
        if (!node) {
            focus_.clear();
            node = &root_;
        }
        std::string key;
        for (std::size_t depth = 0; depth < focus_.size(); ++depth) {
            const TreeMapNode* on = nodeOf(std::span(focus_).first(depth + 1));
            key += '\x1f';
            key += on->label.source.empty() ? "#" + std::to_string(focus_[depth]) : translate(on->label);
        }
        tiles_.clear();
        others_.clear();
        std::vector<std::size_t> path = focus_;
        Packings previous;
        if (fastData && area == laidOutIn_) previous.swap(packings_);
        else packings_.clear();
        layOut(*node, path, key, area, 0, palette.accent, previous);
        if (rtl)
            for (Tile& t : tiles_)
                t.rect.x = area.x + area.right() - t.rect.right();
        laidOutIn_ = area;
        if (retarget) {
            fastDataMotion_ = fastData;
            if (duration > Duration::zero()) {
                progress_.set(0);
                progress_.animateTo(scheduler(), 1, duration, fastData ? Easing::OutCubic : Easing::InOutCubic);
            } else {
                from_.clear();
                progress_.set(1);
            }
        }
        stale_ = restartMotion_ = dataChanged_ = false;
    }

    const float radius = s.barRadius;
    const float pad = 6;
    // How much a label shows: wholly where it fits in its tile, not at all where it does not. Labels move with their tiles
    // as they are eased; one that fitted where its tile was and does not where it goes (or the other way) fades between,
    // cut by its tile meanwhile; the others stay as they are.
    const float progress = progress_.value();
    const float levelLift = solidPieces() ? levelMotion_.amount(progress) : 0;
    const auto eased = [&](const Tile& t, auto&& fit) {
        const float to = fit(t.rect) ? 1.0f : 0.0f;
        if (progress >= 1)
            return to;
        const float from = fit(startRect(t)) ? 1.0f : 0.0f;
        return from + (to - from) * progress;
    };
    if (!tiles_.empty())
        beginEntrance();
    const bool coming = entering();
    liftPiece(hovered_ && *hovered_ < tiles_.size() && !tiles_[*hovered_].parent ? std::optional(tiles_[*hovered_].key) : std::nullopt, mouse_);
    const bool lifts = lifting();
    const auto paintTile = [&](std::size_t i, const Tile& t, const Rect& r) {
        const bool lit = hovered_ == i;
        const float rr = std::min({radius, r.width / 2, r.height / 2});
        if (t.parent) {
            // its name along its top, its children under it, on a dim shade of its color
            const Color body = mix(t.color, palette.window, 0.62f);
            p.fillRoundedRect(r, rr, lit ? mix(body, t.color, 0.25f) : body);
            const std::string name = translate(t.node->label);
            const Size size = textSize(name);
            const float shown = eased(t, [&](const Rect& at) { return size.width + 2 * pad <= at.width && header <= at.height; });
            if (shown > 0) {
                p.pushClip(r);
                drawText(context, name, {rtl ? r.right() - pad : r.x + pad, r.y + header / 2}, withAlpha(s.title, s.title.a * shown), 0,
                         {rtl ? 1.0f : 0.0f, 0.5f});
                const std::string value = format(t.value);
                const float valueWidth = textSize(value).width;
                if (const float also = std::min(shown, eased(t, [&](const Rect& at) { return size.width + valueWidth + 4 * pad <= at.width; }));
                    also > 0)
                    drawText(context, value, {rtl ? r.x + pad : r.right() - pad, r.y + header / 2}, withAlpha(s.text, s.text.a * also), 0,
                             {rtl ? 0.0f : 1.0f, 0.5f});
                p.popClip();
            }
            return;
        }
        const Color color = lit ? mix(t.color, Color{1, 1, 1, t.color.a}, 0.14f) : t.color;
        if (r.width > 4 && r.height > 4)
            paintRaised(p, r, rr, color, {0, 0, 0, 0}, s.barBevel);
        else
            p.fillRect(r, color);
        // its name and its value in it, where they fit
        // (too small for any name: not measured, a treemap of thousands has many)
        if (r.width < 2 * pad + s.fontSize || r.height < s.fontSize + pad)
            return;
        const std::string name = translate(t.node->label);
        const Size size = textSize(name);
        const Color ink = textOn(color);
        const float shown = eased(t, [&](const Rect& at) { return size.width + 2 * pad <= at.width && size.height + pad <= at.height; });
        if (shown > 0) {
            p.pushClip(r);
            const float x = rtl ? r.right() - pad : r.x + pad;
            drawText(context, name, {x, r.y + pad - 2}, withAlpha(ink, ink.a * shown), 0, {rtl ? 1.0f : 0.0f, 0});
            const std::string value = format(t.value);
            const Size vs = textSize(value);
            const float also = std::min(
                shown, eased(t, [&](const Rect& at) { return vs.width + 2 * pad <= at.width && size.height + vs.height + pad <= at.height; }));
            if (also > 0)
                drawText(context, value, {x, r.y + pad - 2 + size.height}, withAlpha(ink, ink.a * 0.72f * also), 0, {rtl ? 1.0f : 0.0f, 0});
            p.popClip();
        }
    };
    // each tile; the one lifted (or coming down) over the others, after them: leaning, its raised side is not under its
    // neighbours
    const auto paintPiece = [&](std::size_t i) {
        const Tile& t = tiles_[i];
        const Rect r = shownRect(t);
        if (r.width < 0.5f || r.height < 0.5f)
            return;
        // coming in: from the start corner across, each tile with its name (by its own start corner: a group no later
        // than what is in it)
        const paint::Painter::Mark mark = coming || lifts || levelLift != 0 ? p.markHere() : paint::Painter::Mark{};
        paintTile(i, t, r);
        if (lifts && !t.parent) {
            const float lean = std::min(1.0f, 155.0f / std::max(r.width, r.height));
            placeLifted(p, mark, pieceLift(t.key) * lean, r, piecePress(t.key));
        }
        if (levelLift != 0)
            tiltLevelPiece(p, mark, r.center(), {1, 0}, levelLift);
        if (coming && area.width > 0 && area.height > 0) {
            const float across = ((rtl ? area.right() - r.right() : r.x - area.x)) / area.width;
            const float order = (across + (r.y - area.y) / area.height) / 2;
            placeArriving(p, mark, pieceArrival(order, std::hash<std::string>{}(t.key)), r);
        }
    };
    std::vector<std::size_t> over;
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        if (lifts && !tiles_[i].parent && pieceLift(tiles_[i].key) > 0)
            over.push_back(i);
        else
            paintPiece(i);
    }
    std::sort(over.begin(), over.end(), [&](std::size_t a, std::size_t b) { return pieceLift(tiles_[a].key) < pieceLift(tiles_[b].key); });
    for (const std::size_t i : over)
        paintPiece(i);
    if (hovered_ && *hovered_ < tiles_.size() && mouse_) {
        const Tile& t = tiles_[*hovered_];
        std::string title;
        const TreeMapNode* node = &root_;
        for (std::size_t i = 0; i < t.path.size(); ++i) {
            node = t.path[i] == othersIndex ? t.node : &node->children[t.path[i]];
            if (i >= focus_.size() || i + 1 == t.path.size()) {
                if (!title.empty())
                    title += separator;
                title += translate(node->label);
            }
        }
        const double whole = t.parentTotal;
        const double value = t.value;
        const ToolTipRow row{t.color, format(value), whole > 0 ? formatNumber(value / whole * 100, 1) + "%" : std::string()};
        paintToolTip(context, *mouse_, title, std::span(&row, 1));
    }
}

std::optional<std::vector<std::size_t>> TreeMap::nodeAt(Point at) const {
    for (std::size_t i = tiles_.size(); i-- > 0;)
        if (shownRect(tiles_[i]).contains(at))
            return tiles_[i].path;
    return std::nullopt;
}

std::optional<Rect> TreeMap::tileRect(std::span<const std::size_t> path) const {
    for (const Tile& t : tiles_)
        if (std::equal(t.path.begin(), t.path.end(), path.begin(), path.end()))
            return shownRect(t);
    return std::nullopt;
}

void TreeMap::onMouse(MouseEvent& event) {
    if (legendMouse(event))
        return;
    const Point at = event.position;
    // the tile of the top level under a point: what a click goes into
    const auto topAt = [&]() -> std::optional<std::vector<std::size_t>> {
        const auto path = nodeAt(at);
        if (!path || path->size() <= focus_.size() || !std::equal(focus_.begin(), focus_.end(), path->begin()))
            return std::nullopt;
        return std::vector<std::size_t>(path->begin(), path->begin() + static_cast<std::ptrdiff_t>(focus_.size() + 1));
    };
    switch (event.type) {
    case MouseEventType::Move: {
        mouse_ = at;
        std::optional<std::size_t> over;
        for (std::size_t i = tiles_.size(); i-- > 0;) {
            if (shownRect(tiles_[i]).contains(at)) {
                over = i;
                break;
            }
        }
        hovered_ = over;
        invalidatePaint();
        return;
    }
    case MouseEventType::Press:
        focus();
        if (event.button == platform::MouseButton::Right || event.button == platform::MouseButton::Back) {
            zoomOut();
            event.handled = true;
            return;
        }
        if (event.button != platform::MouseButton::Left)
            return;
        for (const Crumb& crumb : crumbs_) {
            if (crumb.rect.contains(at)) {
                setFocus(std::vector<std::size_t>(focus_.begin(), focus_.begin() + static_cast<std::ptrdiff_t>(crumb.depth)));
                event.handled = true;
                return;
            }
        }
        if (const auto top = topAt()) {
            const TreeMapNode* node = nodeOf(*top);
            if (node && !node->children.empty()) {
                setFocus(*top);
            } else if (onLeafClicked_) {
                const auto path = nodeAt(at);
                if (path && path->back() != othersIndex) onLeafClicked_(*path);
            }
            event.handled = true;
        }
        return;
    case MouseEventType::Wheel:
        event.handled = true;
        if (event.wheelDelta.y > 0) {
            if (const auto top = topAt())
                if (const TreeMapNode* node = nodeOf(*top); node && !node->children.empty())
                    setFocus(*top);
        } else if (event.wheelDelta.y < 0) {
            zoomOut();
        }
        event.handled = true;
        return;
    case MouseEventType::Release:
        return;
    }
}

void TreeMap::onKey(KeyEvent& event) {
    if (event.pressed && (event.key == platform::Key::Backspace || event.key == platform::Key::Escape) && zoomOut())
        event.handled = true;
}

void TreeMap::onHoverChanged(bool hovered) {
    if (!hovered) {
        hovered_.reset();
        mouse_.reset();
        invalidatePaint();
    }
}

} // namespace glw
