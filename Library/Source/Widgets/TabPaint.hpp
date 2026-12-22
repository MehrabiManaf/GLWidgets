// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// How a stack of tabs over its content is drawn, in the theme's DockStyle: a dock's stacks (Docking.cpp) and a TabView's.
#include <GLWidgets/Core/Geometry.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Theme.hpp>

#include <algorithm>
#include <optional>

namespace glw {

struct PaintContext;
class Widget;

namespace tabs {

constexpr float selectedTabTop = 3;     // dips between the bar's top and the top of the tab shown, among others

DockStyle surfaceStyle(const Widget& stack, const DockStyle& style);

// Leave room for the rounded shoulder of a raised stack, on the leading side in either direction.
inline float leadingInset(const DockStyle& style, float width) {
    return style.islandBevel.relief > 0 ? std::min(style.cornerRadius + style.islandBevel.roundness + 2, width / 4) : 0.0f;
}

// A tab's face, `size` big at its own 0, 0: shown (`active`) or not, under the mouse or pressed. A raised stack's tab shown
// (islandBevel) is drawn by its stack (paintStack): nothing here.
void paintTab(PaintContext& context, const DockStyle& s, Size size, bool active, const VisualState& state);
// A tab's × in `area`, lit under the mouse.
void paintClose(PaintContext& context, const DockStyle& s, const Rect& area, bool hovered);
// The stack under its tabs, `size` big, its bar `bar` high: its background, its edge, the line under the bar; a raised
// stack's slab, and its tab shown (`activeTab`, in the stack's coordinates, cut to `row`, where the tabs show) joined to it.
void paintStack(PaintContext& context, const DockStyle& s, Size size, float bar, std::optional<Rect> activeTab, const Rect& row, float tabDepth = 0);
// Both halves of a Solid tab (the face on the slab and the lettering on the tab) share its pivot and pose.
void placeDroppingTab(paint::Painter& painter, const paint::Painter::Mark& mark, Point localPivot, float amount);

} // namespace tabs
} // namespace glw
