// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// Solid and Glass share the same scene geometry and motion. Each style sets its own surfaces and lighting.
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
    if (t.style == ThemeStyle::Solid) {
        const float relief = t.button.bevel.relief * 0.8f;
        t.button.bevel.relief = relief;
        t.collapsiblePanel.bevel.relief = t.dock.tabBevel.relief = relief;
        // The selected tab and its stack share a face and the same depth at the join.
        t.dock.islandBevel.relief = t.majorTab.bevel.relief = relief;
    }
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
    solid(t, dark);
    const Palette& p = t.palette;
    const Color clear{0, 0, 0, 0};
    const Color rim = withAlpha(mix(p.mutedText, p.accent, 0.22f), dark ? 0.23f : 0.40f);
    const Color panel = mix(p.layer, p.base, dark ? 0.20f : 0.10f);
    const Color control = mix(p.surface, p.layer, dark ? 0.38f : 0.12f);
    const Color hovered = mix(control, p.accent, dark ? 0.23f : 0.12f);
    const Color selected = mix(p.surface, p.accent, dark ? 0.52f : 0.31f);

    // The broad surfaces refract their backdrop. Small controls share the
    // directional highlights and stay inexpensive to draw in a dense panel.
    t.reliefBricks = paint::ReliefBricks{.depth = 1.45f, .roughness = 0.24f, .bevel = 1.65f,
                                         .glass = true, .glassFrom = 2.5f, .frosted = true};
    t.cornerRadius = 5;
    t.dock.cornerRadius = t.card.cornerRadius = 6.5f;
    t.dock.tabRadius = 4.5f;
    t.majorTab.cornerRadius = 4.5f;
    t.button.cornerRadius = t.toolBar.cornerRadius = 4.5f;
    t.lineEdit.cornerRadius = 3.5f;
    t.checkBox.cornerRadius = 2.5f;
    t.collapsiblePanel.cornerRadius = 5.5f;
    t.menu.cornerRadius = 5.5f;
    t.menuBar.cornerRadius *= 0.5f;
    t.node.cornerRadius *= 0.5f;
    t.chart.barRadius *= 0.5f;
    t.scrollBar.cornerRadius = 3;
    t.frame.popupRadius *= 0.5f;
    t.frame.windowRadius *= 0.5f;
    t.dock.floatingOpacity = t.frame.popupOpacity = t.frame.windowOpacity = 0.90f;
    t.frame.blurBehind = true;
    t.dock.islandBevel.relief = 3.0f;
    t.card.bevel.relief = 3.0f;
    t.menu.bevel.relief = t.toolTip.bevel.relief = t.dialog.bevel.relief = 3.0f;
    t.dock.background = panel;
    t.card.background = panel;
    t.card.border = rim;
    t.dock.splitter.thickness = 7;
    t.frame.contentInset = 8;
    t.dock.activeLine = p.accent;
    t.dock.tab = {.normal = clear, .hovered = withAlpha(hovered, 0.73f), .pressed = withAlpha(selected, 0.68f)};
    t.majorTab.active = withAlpha(selected, dark ? 0.75f : 0.64f);
    t.titleBar.background = withAlpha(p.titleBar, dark ? 0.64f : 0.68f);
    t.menuBar.background = clear;
    t.menu.background = t.toolTip.background = t.dialog.background = mix(p.layer, p.surface, 0.23f);
    t.menu.border = t.toolTip.border = t.dialog.border = rim;
    t.menu.highlight = selected;
    t.menu.highlightText = p.text;

    t.button.background = {.normal = withAlpha(control, dark ? 0.79f : 0.85f),
                           .hovered = withAlpha(hovered, 0.92f), .pressed = withAlpha(selected, 0.89f),
                           .focused = withAlpha(hovered, 0.92f), .disabled = withAlpha(control, 0.52f)};
    t.button.border.normal = withAlpha(rim, rim.a * 0.58f);
    t.toolBar.background = clear;
    t.toolBar.button = {.normal = clear, .hovered = withAlpha(hovered, 0.88f), .pressed = withAlpha(selected, 0.87f)};
    t.toolBar.checked = withAlpha(selected, 0.94f);
    t.lineEdit.background = {.normal = withAlpha(p.base, 0.67f), .hovered = withAlpha(p.base, 0.89f),
                             .disabled = withAlpha(p.base, 0.43f)};
    t.lineEdit.border.normal = rim;
    t.checkBox.background.normal = withAlpha(mix(p.base, p.surface, 0.12f), 0.76f);
    t.checkBox.border.normal = withAlpha(rim, dark ? 0.43f : 0.38f);
    t.collapsiblePanel.header.normal = withAlpha(control, 0.74f);
    t.collapsiblePanel.header.hovered = withAlpha(hovered, 0.91f);
    t.collapsiblePanel.content = withAlpha(p.layer, dark ? 0.61f : 0.66f);
    t.collapsiblePanel.border = withAlpha(rim, rim.a * 0.7f);
    t.canvas.background = withAlpha(p.base, dark ? 0.75f : 0.70f);
    t.textEdit.background = withAlpha(p.base, dark ? 0.66f : 0.58f);
    t.textEdit.gutter = withAlpha(p.layer, 0.76f);
    for (ItemViewStyle* view : {&t.itemView, &t.table}) {
        view->cornerRadius = 3.5f;
        view->headerBackground = withAlpha(control, 0.82f);
        view->selected = withAlpha(selected, 0.94f);
        view->row = {.normal = clear, .hovered = withAlpha(hovered, 0.65f), .pressed = withAlpha(selected, 0.78f)};
    }

    const Color accent = p.accent;
    const float high = std::max({accent.r, accent.g, accent.b}), low = std::min({accent.r, accent.g, accent.b});
    const float range = high - low;
    float hue = 0.68f;
    if (range > 0) {
        if (high == accent.r)
            hue = (accent.g - accent.b) / range / 6;
        else if (high == accent.g)
            hue = ((accent.b - accent.r) / range + 2) / 6;
        else
            hue = ((accent.r - accent.g) / range + 4) / 6;
    }
    t.backdrop = paint::Backdrop{.base = p.window, .hue = std::fmod(hue + 1, 1.0f),
                                  .vivid = dark ? 0.86f : 0.55f, .directional = true};
}

} // namespace glw
