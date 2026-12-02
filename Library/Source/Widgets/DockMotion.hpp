// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

#include <array>

namespace glw {

bool isChart(const Widget& widget);
bool isItemViewport(const Widget& widget);
float durationFraction(Duration part, Duration whole);
// The four corners of the floating window on a plane in front of the target.
class LandingPlane {
public:
    LandingPlane(const paint::Painter& painter, Rect window);
    paint::Lifted place(Rect normalized, Rect target, float left) const;
    Rect projected(Rect normalized) const;

private:
    Rect window_;
    paint::Float3 at(float x, float y) const;
    std::array<paint::Float3, 4> corners_;
};
bool usesLocalLanding(LandingMotion motion);
Arrival dockMotion(const Theme& theme, bool fromBehind, std::optional<Rect> from, bool toolbar, bool localLanding,
                   std::optional<LandingMotion> landing, std::optional<RisingMotion> rising);
void paintArriving(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, const Rect& area);
void paintDockFrame(paint::Painter& painter, const paint::Painter::Mark& mark, const Arrival& arrival, Rect area);
void placeDockPage(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& widget,
                   const Arrival& motion, Rect box, const LandingPlane* source);
void placeControl(paint::Painter& painter, const paint::Painter::Mark& mark, const Widget& widget,
                  const Arrival& motion, Rect box, Rect panel, const LandingPlane* source);
void placeRisingChart(paint::Painter& painter, const paint::Painter::Mark& mark, float progress, Rect box, bool spatial);

} // namespace glw
