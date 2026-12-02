// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include "DockMotion.hpp"
#include "MotionTiming.hpp"

#include <GLWidgets/Charts/Chart.hpp>
#include <GLWidgets/Widgets/ListView.hpp>
#include <GLWidgets/Widgets/TableView.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/TreeView.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace glw {

bool isChart(const Widget& widget) {
    return dynamic_cast<const Chart*>(&widget) != nullptr;
}

bool isItemViewport(const Widget& widget) {
    return dynamic_cast<const ListView*>(&widget) || dynamic_cast<const TableView*>(&widget) ||
           dynamic_cast<const TreeView*>(&widget);
}

float durationFraction(Duration part, Duration whole) {
    return std::chrono::duration<float>(part) / std::chrono::duration<float>(whole);
}

LandingPlane::LandingPlane(const paint::Painter& painter, Rect window) : window_(window) {
    // Depth is a design choice. All four rays meet a shallow plane so its
    // perspective matches the floating window without a large jump in depth.
    const float z = std::min(64.0f, painter.camera().eye.z * 0.045f);
    corners_ = {painter.unproject({window.left(), window.top()}, z),
                painter.unproject({window.right(), window.top()}, z),
                painter.unproject({window.left(), window.bottom()}, z),
                painter.unproject({window.right(), window.bottom()}, z)};
}

paint::Float3 LandingPlane::at(float x, float y) const {
    const auto top = corners_[0] + (corners_[1] - corners_[0]) * x;
    const auto bottom = corners_[2] + (corners_[3] - corners_[2]) * x;
    return top + (bottom - top) * y;
}

paint::Lifted LandingPlane::place(Rect normalized, Rect target, float left) const {
    const Point center = normalized.center();
    const auto start = at(center.x, center.y);
    const auto a = at(normalized.left(), normalized.top());
    const auto b = at(normalized.right(), normalized.bottom());
    const float fit = std::min((b.x - a.x) / target.width, (b.y - a.y) / target.height);
    return {.lift = start.z * left,
            .shift = (Point{start.x, start.y} - target.center()) * left,
            .scale = std::lerp(1.0f, fit, left)};
}

Rect LandingPlane::projected(Rect normalized) const {
    return {window_.x + normalized.x * window_.width, window_.y + normalized.y * window_.height,
            normalized.width * window_.width, normalized.height * window_.height};
}

static std::optional<Rect> previousBounds(const Arrival& motion, const Widget& widget) {
    if (!motion.controls) return std::nullopt;
    const auto found = motion.controls->find(&widget);
    if (found == motion.controls->end() || found->second.empty()) return std::nullopt;
    return found->second;
}

namespace {

template<class Motion> struct DockAnimation {
    Motion motion;
    int weight = 1;
};

constexpr DockAnimation<LandingMotion> landingAnimations[]{
    {LandingMotion::Cascade}, {LandingMotion::Swing}, {LandingMotion::Gather},
    {LandingMotion::Glide}, {LandingMotion::Rain, 2},
    {LandingMotion::FallingLeaves, 2}, {LandingMotion::LiftAndSettle}, {LandingMotion::Peel}
};
constexpr DockAnimation<RisingMotion> risingAnimations[]{
    {RisingMotion::FromBehind}, {RisingMotion::Pop}, {RisingMotion::Turn},
    {RisingMotion::Unfold}, {RisingMotion::Bank}, {RisingMotion::Fan},
    {RisingMotion::LiftWave}, {RisingMotion::Pivot}, {RisingMotion::HoverSettle}
};

template<class Motion, std::size_t N>
static Motion pick(const DockAnimation<Motion> (&choices)[N]) {
    int total = 0;
    for (const auto& choice : choices) total += choice.weight;
    int roll = randomWay(total);
    for (const auto& choice : choices) {
        if (roll < choice.weight) return choice.motion;
        roll -= choice.weight;
    }
    return choices[0].motion;
}

} // namespace

bool usesLocalLanding(LandingMotion motion) {
    return motion == LandingMotion::LiftAndSettle || motion == LandingMotion::Peel;
}

Arrival dockMotion(const Theme& theme, bool fromBehind, std::optional<Rect> from, bool toolbar, bool localLanding,
                   std::optional<LandingMotion> landing, std::optional<RisingMotion> rising) {
    Arrival motion;
    motion.fromBehind = fromBehind;
    motion.floatingPanel = fromBehind;
    motion.from = from;
    motion.transition = theme.dock.transition;
    if (motion.transition != DockTransition::Standard) return motion;

    if (fromBehind) {
        if (rising) motion.rising = *rising;
        else if (theme.dock.variedArrivals) {
            // A toolbar's buttons travel individually by default.
            motion.rising = toolbar ? (randomWay(2) == 0 ? RisingMotion::Fan : RisingMotion::LiftWave) : pick(risingAnimations);
        }
        motion.individualControls = motion.rising == RisingMotion::Fan || motion.rising == RisingMotion::LiftWave;
    } else {
        if (landing) motion.landing = *landing == LandingMotion::Bank ? LandingMotion::Glide : *landing;
        else if (theme.dock.variedArrivals) motion.landing = pick(landingAnimations);
        else if (localLanding && theme.reliefBricks) motion.landing = LandingMotion::LiftAndSettle;
        motion.individualControls = landing.has_value() || theme.dock.variedArrivals || usesLocalLanding(motion.landing);
    }
    return motion;
}

static paint::Lifted localLandingPose(const paint::Painter& painter, const Arrival& motion, Rect box,
                                      float t, std::uint32_t key, float strength, Rect from) {
    const bool hasSource = !from.empty();
    const bool peel = motion.landing == LandingMotion::Peel;
    // The entire panel shares a heading, but its pieces can fan out slightly.
    constexpr float tau = 6.2831853f;
    const auto sequence = static_cast<std::uint32_t>(motion.sequence);
    const float angle = tau * glw::motion::vary(0, sequence).start +
                        (key ? 0.55f * (glw::motion::vary(key, sequence).amount - 0.5f) : 0);
    const Point way{std::cos(angle), std::sin(angle)};
    const auto pulse = [t](float turnAt) {
        const float u = t <= turnAt ? t / turnAt : (1 - t) / (1 - turnAt);
        return u * u * (3 - 2 * u);
    };
    const float height = pulse(peel ? 0.37f : 0.29f);
    const float lift = std::min(74.0f, 0.065f * painter.camera().eye.z) * height * strength;
    const Point center = box.center();
    Point approach = hasSource ? from.center() - center : motion.localDrop ? (*motion.localDrop - center) * 0.32f : way * -12;
    if (!hasSource)
        if (const float distance = std::hypot(approach.x, approach.y); distance > 90)
            approach = approach * (90 / distance);
    const float left = 1 - ease(Easing::OutCubic, t);
    const Point projected = center + approach * left + way * ((peel ? 25 : 15) * height * strength);
    const auto at = painter.unproject(projected, lift);
    // In Peel, the edge starts turning before the rest has reached its peak height.
    const float pitch = (peel ? 0.46f * pulse(0.21f) : 0.13f * height) * strength;
    const float fit = hasSource ? std::min(from.width / box.width, from.height / box.height) : 1;
    const float perspective = (painter.camera().eye.z - lift) / painter.camera().eye.z;
    return {.lift = lift, .turn = paint::Quaternion::axisAngle({-way.y, way.x, 0}, pitch),
            .shift = Point{at.x, at.y} - center,
            .scale = std::lerp(1.0f, fit, left) * perspective * (1 + 0.025f * height * strength)};
}

void paintDockFrame(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, Rect area) {
    const float t = arrival.stages->frameProgress;
    if (arrival.transition != DockTransition::Standard) {
        Arrival frame = arrival;
        frame.progress = t;
        paintArriving(painter, mark, frame, area);
        return;
    }
    painter.fade(mark, arrival.opacity);
    if (t >= 1 || area.empty())
        return;
    if (usesLocalLanding(arrival.landing)) {
        painter.placeClipped(mark, area.center(), localLandingPose(painter, arrival, area, t, 0, 0.55f, arrival.from.value_or(Rect{})));
        return;
    }

    const Rect from = arrival.from.value_or(Rect{area.x, area.y - 24, area.width, area.height});
    const float travel = ease(Easing::InOutCubic, t);
    const float arc = 4 * travel * (1 - travel);
    const Point center = area.center();
    const Point direction = from.center() - center;
    const float lift = 34 * (1 - travel) + 24 * arc;
    const auto at = painter.unproject(center + direction * (1 - travel) + Point{0, -8 * arc}, lift);
    const float fit = std::min(from.width / area.width, from.height / area.height);
    const float perspective = (painter.camera().eye.z - lift) / painter.camera().eye.z;
    const float tilt = arrival.landing == LandingMotion::Swing ? -0.18f : -0.055f;
    painter.placeClipped(mark, center, {.lift = lift, .turn = paint::Quaternion::axisAngle({1, 0, 0}, tilt * arc),
        .shift = Point{at.x, at.y} - center, .scale = std::lerp(fit, 1.0f, travel) * perspective});
}

void placeDockPage(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& widget,
                   const Arrival& motion, Rect box, const LandingPlane* source) {
    if (box.empty()) return;
    const auto previous = source ? previousBounds(motion, widget) : std::nullopt;
    if (usesLocalLanding(motion.landing)) {
        const float t = glw::motion::phase(motion.progress, 0, 0.62f);
        if (t >= 1) return;
        const auto key = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&widget) >> 4);
        const Rect from = previous ? source->projected(*previous) : Rect{};
        auto pose = localLandingPose(painter, motion, box, t, key, 0.68f, from);
        pose.turn = {};  // The plot's own entrance animates the rotations of its pieces.
        pose.alpha = ease(Easing::OutCubic, 4 * t);
        painter.placeClipped(mark, box.center(), pose);
        return;
    }
    const float t = glw::motion::phase(motion.progress, 0, previous ? 0.52f : 0.28f);
    if (t >= 1) return;
    const float left = 1 - ease(Easing::OutCubic, t);
    auto pose = previous ? source->place(*previous, box, left) : paint::Lifted{.shift = {0, -8 * left}};
    pose.alpha = 1 - left;
    painter.placeClipped(mark, box.center(), pose);
}

// Each control has one clock and one pivot for its face, text and decorations.
void placeControl(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& widget,
                  const Arrival& motion, Rect box, Rect panel, const LandingPlane* window) {
    if (box.empty() || panel.empty())
        return;
    const Point center = box.center();
    const float column = std::clamp((center.x - panel.x) / panel.width, 0.0f, 1.0f);
    const float row = std::clamp((center.y - panel.y) / panel.height, 0.0f, 1.0f);
    float order = box == panel ? 0.0f : 0.72f * row + 0.28f * column;
    const auto key = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&widget) >> 4);
    float reach = 1;
    if (box != panel) {
        const bool toolbar = dynamic_cast<const ToolBar*>(widget.parent()) != nullptr;
        if (toolbar || motion.stages) {
            const auto noise = glw::motion::vary(key, static_cast<std::uint32_t>(motion.sequence));
            const bool scattered = motion.landing == LandingMotion::Rain || motion.landing == LandingMotion::FallingLeaves;
            order = std::lerp(order, noise.start, toolbar ? 1.0f : scattered ? 0.8f : 0.4f);
            if (motion.stages) reach = std::lerp(0.8f, 1.2f, noise.amount);
        }
    }
    const float t = glw::motion::phase(motion.progress, 0.24f * order, 0.76f + 0.24f * order);
    if (t >= 1)
        return;
    if (!motion.fromBehind && usesLocalLanding(motion.landing)) {
        const auto previous = window ? previousBounds(motion, widget) : std::nullopt;
        const Rect from = previous ? window->projected(*previous) : Rect{};
        auto pose = localLandingPose(painter, motion, box, t, key, reach, from);
        pose.alpha = ease(Easing::OutCubic, 4 * t);
        painter.placeClipped(mark, center, pose);
        return;
    }
    const float e = t * t * (3 - 2 * t);
    const float left = 1 - e;
    const float arc = 4 * e * left * reach;
    constexpr float pi = 3.14159265f;
    const float side = 2 * column - 1;
    paint::Lifted pose;
    if (motion.fromBehind) {
        // Open like a fan from the bottom centre, or surface in a wave from the lower edge.
        pose.alpha = std::min(1.0f, t * 6);
        if (motion.rising == RisingMotion::Fan) {
            pose.shift = {(panel.center().x - center.x) * 0.45f * left, 24 * left};
            pose.turn = paint::Quaternion::axisAngle({0, 0, 1}, -0.24f * side * left);
            pose.scale = 1 - 0.15f * left;
            pose.lift = -28 * left;
        } else {
            pose.shift = {0, 32 * left - 5 * arc};
            pose.turn = paint::Quaternion::axisAngle({1, 0, 0}, 0.50f * left);
            pose.lift = -45 * left + 14 * arc;
        }
    } else {
        const auto was = previousBounds(motion, widget);
        if (motion.stages) {
            if (was && window) pose = window->place(*was, box, left);
            else pose.shift.y = -16 * left;
            pose.alpha = ease(Easing::OutCubic, 4 * t);
        } else if (was) {
            pose.shift = (was->center() - center) * left;
            const float fit = std::min(was->width / box.width, was->height / box.height);
            pose.scale = std::lerp(1.0f, fit, left);
        } else if (motion.from && !motion.from->empty()) {
            const float fit = std::min(motion.from->width / panel.width, motion.from->height / panel.height);
            const Point origin = motion.from->center() + (center - panel.center()) * fit;
            pose.shift = (origin - center) * left;
            pose.scale = std::lerp(1.0f, fit, left);
        }
        switch (motion.landing) {
        case LandingMotion::Rain: {
            const float rebound = std::max(0.0f, (t - 0.80f) / 0.20f);
            pose.shift = pose.shift + Point{-14 * arc, -34 * arc - 3 * std::sin(pi * rebound)};
            pose.turn = paint::Quaternion::axisAngle({0, 0, 1}, 0.12f * arc);
            break;
        }
        case LandingMotion::FallingLeaves: {
            const float sway = std::sin(2 * pi * t) * arc;
            pose.shift = pose.shift + Point{20 * sway, -26 * arc};
            pose.turn = paint::Quaternion::axisAngle({0, 1, 0}, 0.48f * sway);
            break;
        }
        case LandingMotion::Swing:
            pose.turn = paint::Quaternion::axisAngle({1, 0, 0}, 0.65f * arc);
            break;
        case LandingMotion::Gather:
            pose.shift = pose.shift + Point{24 * side * arc, -12 * arc};
            break;
        case LandingMotion::Cascade:
            pose.shift.y -= 24 * arc;
            break;
        case LandingMotion::Bank:
        case LandingMotion::Glide:
        case LandingMotion::LiftAndSettle:
        case LandingMotion::Peel:
            break;
        }
        pose.lift += 16 * arc;
    }
    painter.placeClipped(mark, center, pose);
}

// The chart's own entrance owns all piece rotations, scatter and staggering.
// Its carrier only translates/scales the complete chart and settles early.
void placeRisingChart(paint::Painter& painter, const paint::Painter::Mark& mark, float progress, Rect box, bool spatial) {
    const float t = glw::motion::phase(progress, 0, 0.45f);
    if (t >= 1 || box.empty()) return;
    const float left = 1 - ease(Easing::OutCubic, t);
    painter.placeClipped(mark, box.center(), {.lift = spatial ? -12 * left : 0,
                                            .shift = {0, 10 * left}, .scale = 1 - 0.025f * left});
}

static void placePlanarArrival(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, Rect area) {
    const float t = std::clamp(arrival.progress, 0.0f, 1.0f);
    if (t >= 1 || area.empty())
        return;
    const bool soft = arrival.transition == DockTransition::Soft;
    const float remaining = 1 - t;
    const float progress = soft ? 1 - remaining * remaining * remaining : 1 - remaining * remaining * remaining * remaining;
    const float fade = soft ? 0.18f : 0.09f;
    const float alphaT = std::clamp(t / fade, 0.0f, 1.0f);
    paint::Lifted pose;
    pose.alpha = alphaT * alphaT * (3 - 2 * alphaT);
    if (arrival.from && !arrival.from->empty()) {
        const float fit = std::min(arrival.from->width / area.width, arrival.from->height / area.height);
        pose.shift = (arrival.from->center() - area.center()) * (1 - progress);
        pose.scale = fit + (1 - fit) * progress;
    } else if (soft) {
        pose.shift.y = (arrival.fromBehind ? 18.0f : -14.0f) * (1 - progress);
        pose.scale = arrival.fromBehind ? 0.97f + 0.03f * progress : 0.98f + 0.02f * progress;
        pose.scale += 0.025f * std::sin(3.14159265f * progress) * progress;
    } else {
        pose.shift.x = (arrival.fromBehind ? -14.0f : 14.0f) * (1 - progress);
    }
    painter.placeClipped(mark, area.center(), pose);
}

// A tab travels as one piece and makes contact with the stack, with a short rebound.
static void placeCascadeTab(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& motion, Rect box) {
    if (box.empty()) return;
    constexpr float contact = 0.78f;
    constexpr float pi = 3.14159265f;
    const float travel = ease(Easing::OutCubic, glw::motion::phase(motion.progress, 0, contact));
    const float left = 1 - travel;
    const float after = glw::motion::phase(motion.progress, contact, 1);
    const float rebound = std::sin(pi * after) * (1 - after);
    const Rect from = motion.from && !motion.from->empty() ? *motion.from : box;
    const Point center = box.center();
    const Point projected = center + (from.center() - center) * left + Point{0, -4 * rebound};
    const float lift = std::min(44.0f, painter.camera().eye.z * 0.045f) * left + 6 * rebound;
    const auto at = painter.unproject(projected, lift);
    const float fit = std::min(from.width / box.width, from.height / box.height);
    const float perspective = (painter.camera().eye.z - lift) / painter.camera().eye.z;
    painter.placeClipped(mark, center, {.lift = lift, .turn = paint::Quaternion::axisAngle({1, 0, 0}, -0.18f * left),
        .shift = Point{at.x, at.y} - center, .scale = std::lerp(1.0f, fit, left) * perspective * (1 + 0.025f * rebound)});
}

// Float within the new window. Keep the whole panel on a common plane and
// make the silhouette smaller on entry so the new window does not cut it off.
static void placeFloatingPanel(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& motion, Rect box) {
    if (box.empty()) return;
    const float t = motion.progress;
    const float eased = ease(Easing::OutCubic, t);
    const float left = 1 - eased;
    const float alpha = ease(Easing::OutCubic, t * 3.2f);
    paint::Lifted pose{.lift = -64 * left, .alpha = alpha, .scale = 1 - 0.10f * left};
    if (motion.rising == RisingMotion::Pivot) {
        const float side = (motion.sequence & 1u) ? -1.0f : 1.0f;
        const float turn = 1 - ease(Easing::OutBack, t);
        pose.turn = paint::Quaternion::tilt(0.13f * left, side * 0.86f * turn, -side * 0.045f * left);
        pose.shift = {side * 8 * left, 9 * left};
    } else if (motion.rising == RisingMotion::HoverSettle) {
        const float rebound = std::sin(3.14159265f * t) * t * (1 - t);
        pose.lift = -42 * left + 35 * rebound;
        pose.shift.y = 13 * left;
        pose.turn = paint::Quaternion::axisAngle({1, 0, 0}, -0.18f * left + 0.15f * rebound);
        pose.scale = 1 - 0.06f * left + 0.045f * rebound;
    }
    painter.placeClipped(mark, box.center(), pose);
}

// What was drawn since mark arriving in the target's coordinates.
void paintArriving(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, const Rect& area) {
    painter.fade(mark, arrival.opacity);
    if (arrival.progress >= 1) return;
    if (arrival.transition != DockTransition::Standard) {
        placePlanarArrival(painter, mark, arrival, area);
        return;
    }
    if (arrival.fromBehind && (arrival.rising == RisingMotion::Pivot || arrival.rising == RisingMotion::HoverSettle ||
                               (arrival.floatingPanel && arrival.rising == RisingMotion::FromBehind))) {
        placeFloatingPanel(painter, mark, arrival, area);
        return;
    }
    if (!arrival.fromBehind && arrival.dockTab && arrival.landing == LandingMotion::Cascade) {
        placeCascadeTab(painter, mark, arrival, area);
        return;
    }
    if (!arrival.fromBehind && usesLocalLanding(arrival.landing)) {
        if (!area.empty())
            painter.placeClipped(mark, area.center(), localLandingPose(painter, arrival, area, arrival.progress, 0, 0.90f, arrival.from.value_or(Rect{})));
        return;
    }
    if (arrival.fromBehind && arrival.rising == RisingMotion::Bank) {
        Point direction{0, 1};
        if (arrival.hinge == paint::Edge::Left || arrival.hinge == paint::Edge::Right)
            direction = {arrival.hinge == paint::Edge::Left ? 1.0f : -1.0f, 0};
        else if (arrival.hinge == paint::Edge::Bottom)
            direction = {0, -1};
        painter.bankIn(mark, arrival.progress, area, direction, arrival.from);
    } else if (arrival.fromBehind) {
        if (arrival.rising == RisingMotion::Pop)
            painter.popIn(mark, arrival.progress, area);
        else if (arrival.rising == RisingMotion::Turn)
            painter.turnIn(mark, arrival.progress, area);
        else if (arrival.rising == RisingMotion::Unfold)
            painter.unfoldIn(mark, arrival.progress, area, arrival.hinge);
        else
            painter.riseIn(mark, arrival.progress, area);
    } else if (arrival.landing == LandingMotion::Rain || arrival.landing == LandingMotion::FallingLeaves) {
        using Path = paint::Painter::FallPath;
        const Rect& source = arrival.from && !arrival.from->empty() ? *arrival.from : area;
        painter.arriveFrom(mark, arrival.progress, area, source, arrival.landing == LandingMotion::Rain ? Path::Rain : Path::FallingLeaves);
    } else if (arrival.landing == LandingMotion::Glide || arrival.landing == LandingMotion::Bank) {
        painter.glideIn(mark, arrival.progress, area, arrival.from.value_or(area));
    } else if (arrival.from && arrival.landing == LandingMotion::Swing) {
        painter.swingIn(mark, arrival.progress, area, *arrival.from);
    } else if (arrival.from && arrival.landing == LandingMotion::Gather) {
        painter.gatherIn(mark, arrival.progress, area, *arrival.from);
    } else {
        // (from somewhere: moving together, drawn in their order; from nowhere: falling through one another)
        painter.setDepthTest(!arrival.from);
        painter.fallIn(mark, arrival.progress, area, arrival.from);
    }
}

} // namespace glw
