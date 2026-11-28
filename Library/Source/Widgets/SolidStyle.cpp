// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// The Solid style, Plastic in three dimensions, and Glass, Plastic of glass. Everything they are lives here, as data the
// widgets already know: Solid's raised controls drawn as bricks (Painter::setReliefBricks, through Theme::reliefBricks),
// the camera they are seen from, docked panels arriving (DockStyle::landing, rising); Glass's reliefs of glass
// (Theme::glassReliefs). No widget asks for them by name.
#include <GLWidgets/Widgets/Theme.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace glw {

namespace {

// Solid's shapes, Glass's too: their corners (as seen from above) about as round as Plastic's, the edges of their tops
// rounding over little (a solid's corner is no rounder than its edge: Painter::drawBrick).
void shapes(Theme& t) {
    t.cornerRadius = 5;
    t.button.cornerRadius = 6;
    t.button.bevel.roundness = 2.25f;
    t.toolBar.cornerRadius = t.menuBar.cornerRadius = t.menu.cornerRadius = 4;
    t.toolBar.bevel.roundness = 1.8f;
    t.collapsiblePanel.cornerRadius = 7;
    t.collapsiblePanel.bevel.roundness = 2.25f;
    t.lineEdit.cornerRadius = 5;
    t.lineEdit.bevel.roundness = 2.0f;
    t.checkBox.cornerRadius = 4;
    t.checkBox.bevel.roundness = t.checkBox.checkedBevel.roundness = 1.5f;
    for (ItemViewStyle* view : {&t.itemView, &t.table}) {
        view->cornerRadius = 5;
        view->headerBevel.roundness = view->rowBevel.roundness = 1.8f;
    }
    t.dock.cornerRadius = t.card.cornerRadius = 6;
    t.dock.tabRadius = 5;
    t.majorTab.cornerRadius = 7;
    t.node.cornerRadius = 10;
    t.node.bevel.roundness = 3.0f;
    t.node.bodyBevel.roundness = 3.25f;
    t.chart.barRadius = 4;
    t.chart.barBevel.roundness = 1.5f;
}

} // namespace

void Theme::solid(Theme& t, bool dark) {
    plastic(t, dark);
    shapes(t);
    t.dock.transition = DockTransition::Standard;
    t.motion.popupSlide = 6;
    t.dock.islandBevel.relief = 1.0f;
    t.dock.islandBevel.edge = 0.65f;
    t.dock.tabBevel.relief = 1.4f;
    t.majorTab.bevel.relief = 1.6f;
    // menus, tooltips, dialogs: slabs over the window; a menu, a tooltip rising into its window, a dialog landing in it
    t.menu.bevel = t.toolTip.bevel = t.dialog.bevel = {.relief = 0.65f, .roundness = 1.5f, .edge = 1.75f};
    // ... a menu's item under the mouse a key raised on its slab
    t.menu.highlightBevel = {.shadow = {0, 0, 0, dark ? 0.42f : 0.18f}, .relief = 1.1f, .roundness = 1.5f};
    t.motion.popupEntrance = PopupEntrance::Rise;
    t.motion.dialogEntrance = PopupEntrance::Land;
    t.motion.varied = false;
    t.motion.variedMenus = true;
    t.button.hoverLift = 2.75f;
    // a table's column headers keys of their own; the selection moving from row to row (a brick sliding)
    for (ItemViewStyle* view : {&t.itemView, &t.table}) {
        view->headerGap = 2;
        view->slideSelection = true;
        view->flipSorted = true;            // a header popping up and rocking as its order changes
        // the rows' highlights keys raised on the view: solid colors (not tints of what is under them), the one selected
        // of the accent, the one under the mouse a step above the view, down as it is pressed
        const Palette& p = t.palette;
        view->selected = mix(p.layer, p.accent, dark ? 0.68f : 0.48f);
        view->row = {.normal = {0, 0, 0, 0}, .hovered = mix(p.layer, p.surface, 0.82f), .pressed = mix(p.layer, p.surface, 0.58f)};
    }
    // a collapsible panel's widgets coming out from under its header, one after another
    t.collapsiblePanel.cascade = true;
    // a spin box's arrows keys in its field; a splitter's handle a groove (a bar raised out of it as it is taken); the
    // status bar a groove along the bottom of the window
    t.lineEdit.stepperBevel = {.relief = 0.9f, .roundness = 1.25f};
    t.splitter.grooveWidth = 3;
    t.splitter.groove = {.relief = 0.8f, .roundness = 1};
    t.statusBar = {.bevel = {.relief = 1.0f, .roundness = 1.5f}, .inset = 2};
    // a node lifted while it is dragged
    t.node.dragLift = 10;
    // a check box's brick falling into its box as it is checked
    t.checkBox.checkDrop = 14;
    // a scroll bar's thumb a brick in a groove
    t.scrollBar.track = t.lineEdit.background.normal;
    t.scrollBar.trackBevel = {.relief = 0.9f, .roundness = 1.5f};
    t.scrollBar.thumb = t.button.background;
    t.scrollBar.thumbBevel = {.relief = 1.1f, .roundness = 1.25f};
    // what stands on what it is on: its shadow under it a little darker
    const Color shadow{0, 0, 0, dark ? 0.52f : 0.24f};
    t.button.bevel.shadow = t.toolBar.bevel.shadow = t.collapsiblePanel.bevel.shadow = t.checkBox.checkedBevel.shadow = shadow;
    t.itemView.headerBevel.shadow = t.table.headerBevel.shadow = shadow;
    t.itemView.rowBevel.shadow = t.table.rowBevel.shadow = shadow;
    // More pronounced reliefs and a softly rounded rim catch Plastic's highlight
    // while keeping Solid's thin three-dimensional bodies.
    for (Bevel* bevel : {&t.button.bevel, &t.toolBar.bevel, &t.collapsiblePanel.bevel, &t.lineEdit.bevel,
                         &t.lineEdit.stepperBevel, &t.checkBox.bevel, &t.checkBox.checkedBevel,
                         &t.itemView.headerBevel, &t.itemView.rowBevel, &t.table.headerBevel, &t.table.rowBevel,
                         &t.dock.tabBevel, &t.dock.islandBevel, &t.card.bevel, &t.majorTab.bevel,
                         &t.node.bevel, &t.node.bodyBevel, &t.chart.barBevel, &t.menu.bevel, &t.menu.highlightBevel,
                         &t.toolTip.bevel, &t.dialog.bevel, &t.statusBar.bevel, &t.splitter.groove,
                         &t.scrollBar.trackBevel, &t.scrollBar.thumbBevel})
        bevel->relief *= 1.2f;
    t.reliefBricks = paint::ReliefBricks{.depth = 2.25f, .roughness = 0.20f, .bevel = 0.8f};
    // seen from a little nearer than by default: their sides show toward the window's edges
    t.cameraDistance = 0.9f;
    // panels docked from a floating window fall into their places; floated, they rise into their window from behind it
    t.dock.landing = std::chrono::milliseconds(750);
    t.dock.rising = std::chrono::milliseconds(500);
    t.dock.variedArrivals = true;           // vary the arrival on each docking operation
    // a chart's bars, tiles and slices (solids) coming in a little slower than the rest: one after another, in space
    t.chart.entrance = std::chrono::milliseconds(380);
}

void Theme::glass(Theme& t, bool dark) {
    // Plastic's reliefs, of glass: its controls, and the slabs they stand on (a stack's, a card's), showing what is under
    // them, the window's own
    plastic(t, dark);
    t.dock.transition = DockTransition::Standard;
    t.dock.landing = t.dock.rising = std::chrono::milliseconds(0);
    t.dock.variedArrivals = false;
    t.motion.popupSlide = 6;
    // shaped as Solid's solids: their corners as round, their tops flat to a sharp edge (no rounded rim), lit as Plastic's
    // reliefs are, of glass
    t.cornerRadius = 4;
    t.button.cornerRadius = 5;
    t.button.bevel.roundness = 2;
    t.toolBar.cornerRadius = t.menuBar.cornerRadius = t.menu.cornerRadius = 4;
    t.toolBar.bevel.roundness = 1.6f;
    t.collapsiblePanel.cornerRadius = 6;
    t.collapsiblePanel.bevel.roundness = 2;
    t.lineEdit.cornerRadius = 4;
    t.lineEdit.bevel.roundness = 1.75f;
    t.checkBox.cornerRadius = 3;
    t.checkBox.bevel.roundness = t.checkBox.checkedBevel.roundness = 1.25f;
    for (ItemViewStyle* view : {&t.itemView, &t.table}) {
        view->cornerRadius = 4;
        view->headerBevel.roundness = view->rowBevel.roundness = 1.6f;
    }
    t.dock.cornerRadius = t.card.cornerRadius = 5;
    t.dock.tabRadius = 4;
    t.majorTab.cornerRadius = 6;
    t.node.cornerRadius = 8;
    t.node.bevel.roundness = 2.75f;
    t.node.bodyBevel.roundness = 3;
    t.chart.barRadius = 3;
    t.chart.barBevel.roundness = 1.25f;
    t.glassReliefs = paint::GlassReliefs{.from = 0.5f, .glossy = true, .bevel = 0};
    // the windows' background pools of color and sheens of light (around the accent's hue, a little away from it), for
    // the glass to show something
    const Color a = t.palette.accent;
    const float high = std::max({a.r, a.g, a.b}), low = std::min({a.r, a.g, a.b});
    float hue = 0;
    if (high > low) {
        if (high == a.r)
            hue = std::fmod((a.g - a.b) / (high - low) / 6 + 1, 1.0f);
        else if (high == a.g)
            hue = ((a.b - a.r) / (high - low) + 2) / 6;
        else
            hue = ((a.r - a.g) / (high - low) + 4) / 6;
    }
    t.backdrop = paint::Backdrop{.base = t.frame.background, .hue = std::fmod(hue + 0.55f, 1.0f), .vivid = dark ? 1.0f : 0.8f};
}

} // namespace glw
