// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include "Widgets/TabPaint.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/Panel.hpp>
#include <GLWidgets/Widgets/TabView.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

#include <algorithm>

namespace glw::tabs {

DockStyle surfaceStyle(const Widget& stack, const DockStyle& style) {
    // Alternate two tones on nested stacks. A card or a different form
    // palette starts a new surface, and a hidden tab strip paints no slab.
    bool nested = false;
    for (auto* parent = stack.parent(); parent; parent = parent->parent()) {
        if (const auto* card = dynamic_cast<const Card*>(parent)) {
            if (card->style().background == style.background) nested = !nested;
            break;
        }
        if (const auto* view = dynamic_cast<const TabView*>(parent)) {
            if (!view->tabBarVisible()) continue;
            if (view->style().background != style.background) break;
        } else if (const auto* dock = dynamic_cast<const DockTabs*>(parent)) {
            if (dock->style().background != style.background) break;
        } else continue;
        nested = !nested;
    }
    if (!nested) return style;
    auto result = style;
    const auto tint = [&](Color face) { return mix(face, withAlpha(style.text, face.a), 0.085f); };
    result.background = tint(style.background);
    result.selectedTab = tint(style.selectedTab);
    return result;
}

void paintTab(PaintContext& context, const DockStyle& s, Size size, bool active, const VisualState& state) {
    paint::Painter& p = context.painter;
    const Rect r{0, 0, size.width, size.height};
    if (!s.tabsJoined) {
        // standing on the bar as a control: the one shown raised, one under the mouse lighter (raised too)
        const Rect key = r.inflated(-3);
        const float radius = std::min(s.tabRadius, key.height / 2);
        if (active)
            paintRaised(p, key, radius, s.selectedTab, {0, 0, 0, 0}, s.tabBevel, state.pressed);
        else if (state.hovered && s.tabBevel.relief > 0)
            paintRaised(p, key, radius, s.tab.resolve(state), {0, 0, 0, 0}, s.tabBevel, state.pressed);
        else
            p.fillRoundedRect(key, radius, s.tab.resolve(state));
    } else if (active) {
        // as Fusion's: raised over the bar, lit at its top, its edge around it but under it, where it joins its content
        // (its lower corners and edge below the bar, cut)
        const Rect shape{0, selectedTabTop, r.width, r.height - selectedTabTop + std::max(s.tabRadius, 2.0f)};
        const float radius = s.tabRadius;
        if (s.islandBevel.relief > 0)
            return;         // a raised stack's: the stack draws it, joined to its slab
        if (s.tabBevel.relief > 0) {
            // a relief of its content's color, its lower edge under the bar (cut): its face the content's
            const Rect taller{shape.x, shape.y, shape.width, shape.height + s.tabBevel.roundness + 2};
            p.pushClip(r);
            p.fillRelief(taller, radius, s.tabBevel.relief, s.tabBevel.roundness, s.selectedTab);
            p.popClip();
            p.fillRect({1, r.height - 1, r.width - 2, 1}, s.background);
            return;
        }
        p.pushClip(r);
        p.fillRoundedRect(shape, radius, s.selectedTab, s.background);
        p.strokeRoundedRect(shape.inflated(-1), std::max(0.0f, radius - 1), 1, s.selectedTabHighlight, withAlpha(s.selectedTabHighlight, 0));
        p.strokeRoundedRect(shape, radius, 1, s.selectedTabBorder);
        p.popClip();
        p.fillRect({1, r.height - 1, r.width - 2, 1}, s.background);     // the hairline under the bar open under it
    } else if (state.hovered && s.tabBevel.relief > 0) {
        const Rect key = r.inflated(-3);
        paintRaised(p, key, std::min(s.tabRadius, key.height / 2), s.tab.resolve(state), {0, 0, 0, 0}, s.tabBevel, state.pressed);
    } else {
        p.fillRoundedRect(r.inflated(-3), s.cornerRadius, s.tab.resolve(state));
    }
}

void paintClose(PaintContext& context, const DockStyle& s, const Rect& area, bool hovered) {
    paint::Painter& p = context.painter;
    if (hovered)
        p.fillRoundedRect(area, s.cornerRadius, context.ui.theme.palette.hover);
    const Point m = area.center();
    p.drawLine({m.x - 4, m.y - 4}, {m.x + 4, m.y + 4}, 1.2f, s.text);
    p.drawLine({m.x - 4, m.y + 4}, {m.x + 4, m.y - 4}, 1.2f, s.text);
}

void placeDroppingTab(paint::Painter& painter, const paint::Painter::Mark& mark, Point localPivot, float amount) {
    const Point pivot = painter.transform().map(localPivot);
    const auto eye = painter.camera().eye;
    const float lift = std::min(32.0f, eye.z * 0.05f) * amount;
    // Travel along the ray from the tab to the eye, so even a tab near the screen edge lands over its slot.
    const Point shift{(eye.x - pivot.x) * lift / eye.z, (eye.y - pivot.y) * lift / eye.z};
    painter.placeClipped(mark, pivot, {.lift = lift, .turn = paint::Quaternion::axisAngle({1, 0, 0}, -0.16f * amount),
                                       .shift = shift, .scale = 1 + 0.035f * amount});
}

void paintStack(PaintContext& context, const DockStyle& s, Size size, float bar, std::optional<Rect> activeTab, const Rect& row, float tabDepth) {
    paint::Painter& p = context.painter;
    const Rect r{0, 0, size.width, size.height};
    if (s.islandBevel.relief > 0) {
        // raised: a slab of its background under its bar, the tab shown a relief as high joined to it, its lower part
        // over the slab's top edge (cut there): a folder's tab, its face the slab's
        const Bevel& slab = s.islandBevel;
        const auto reliefBricks = p.reliefBricks();
        if (reliefBricks && reliefBricks->bevel == 0 && slab.edge > 0) {
            auto softened = *reliefBricks;
            softened.bevel = slab.edge;
            p.setReliefBricks(softened);
        }
        // the tab shown within the row (scrolled): the slab's top joined to it there (one piece, no edge between them)
        const bool tabbed = bar >= 1 && activeTab;
        const float left = tabbed ? std::max(activeTab->x, row.x) - 1 : 0;
        const float right = tabbed ? std::min(activeTab->x + activeTab->width, row.x + row.width) + 1 : 0;
        const bool frosted = reliefBricks && reliefBricks->frosted && p.glassAt(slab.relief);
        const float joinBevel = frosted && p.reliefBricks()->bevel > 0 ? p.reliefBricks()->bevel : slab.roundness;
        paint::Joined under;
        if (tabbed && right > left) {
            const float shoulder = frosted ? joinBevel : s.tabRadius;
            under.topFrom = left + shoulder;
            under.topTo = right - shoulder;
            under.top = !frosted || under.topTo > under.topFrom;
        }
        paintRaised(p, {0, bar, r.width, std::max(0.0f, r.height - bar)}, s.cornerRadius, s.background, {0, 0, 0, 0}, slab, false, under);
        if (tabbed && right > left) {
            const Rect& tab = *activeTab;
            const float top = std::max(0.0f, tab.y + selectedTabTop);
            // down to the slab's edge, its bottom joined onto the slab; of glass, further over the slab's top (its edge,
            // its lens there), one piece with it (Painter.hlsl's kind 6, open at its bottom: 10 dips and its corners' over)
            const bool flatGlass = context.ui.theme.glassReliefs && !reliefBricks && p.glassAt(slab.relief);
            const float over = flatGlass ? 10 : frosted ? joinBevel + 0.5f : slab.roundness;
            const Rect shape{tab.x, top, tab.width, bar - top + over + (flatGlass ? s.tabRadius : s.tabBevel.roundness + 2)};
            const auto face = tabDepth > 0 ? p.mark() : paint::Painter::Mark{};
            p.pushClip({left, 0, right - left, bar + over});
            p.fillRelief(shape, s.tabRadius, slab.relief, s.tabBevel.roundness, s.background, {.bottom = true, .onto = true});
            p.popClip();
            if (tabDepth > 0)
                placeDroppingTab(p, face, tab.center(), tabDepth);
        }
        p.setReliefBricks(reliefBricks);
        return;
    }
    p.fillRoundedRect(r, s.cornerRadius, s.background);
    p.strokeRoundedRect(r, s.cornerRadius, 1, s.border);
    if (bar >= 1)
        p.fillRect({s.cornerRadius / 2, bar - 1, std::max(0.0f, r.width - s.cornerRadius), 1}, s.separator);
}

} // namespace glw::tabs
