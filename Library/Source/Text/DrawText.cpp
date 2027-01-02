// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Text/DrawText.hpp>
#include "Text/FontImpl.hpp"

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/GlyphAtlas.hpp>
#include <GLWidgets/Text/TextLayout.hpp>

#include <algorithm>
#include <cmath>

namespace glw::text {

void drawText(paint::Painter& painter, GlyphAtlas& atlas, const TextLayout& layout, Point origin, Color color) {
    drawText(painter, atlas, layout, origin, color, {});
}

void drawText(paint::Painter& painter, GlyphAtlas& atlas, const TextLayout& layout, Point origin, Color color,
              std::span<const ColorSpan> spans) {
    const paint::Transform& transform = painter.transform();
    const float pixelsPerDip = painter.pixelsPerDip();
    const float pixelScale = transform.scale * pixelsPerDip;
    if (color.a <= 0 && spans.empty())
        return;
    if (!layout.style().fonts.empty()) {
        const auto& font = layout.style().fonts.front()->impl();
        if (font.underline || font.strikeout) {
            const float em = layout.style().size;
            const float width = std::max(1.0f / pixelScale, em / 16);
            for (const auto& line : layout.lines()) {
                const auto mark = [&](float y) {
                    painter.fillRect({origin.x + line.left, origin.y + line.baseline + y, line.width, width}, color);
                };
                if (font.underline) mark(em * 0.24f);
                if (font.strikeout) mark(-em * 0.3f);
            }
        }
    }
    const PixelSize atlasSize = atlas.size();
    // zoomed (a canvas's text): distance fields, made once and sharp at any scale, instead of a bitmap for each size
    const bool fields = atlas.hasFields() && std::abs(transform.scale - 1.0f) > 1e-3f;
    const PixelSize fieldSize = fields ? atlas.fieldAtlasSize() : PixelSize{1, 1};
    const Point fieldRange{GlyphAtlas::fieldRange / static_cast<float>(fieldSize.width),
                           GlyphAtlas::fieldRange / static_cast<float>(fieldSize.height)};
    // the clip on the target, in pixels: a long line's glyphs out of it are not even looked up
    const Rect clip = painter.cullingBounds();
    const float clipLeft = clip.x * pixelsPerDip, clipRight = clip.right() * pixelsPerDip;
    for (const PositionedGlyph& g : layout.glyphs()) {
        const float pixelSize = g.size * pixelScale;
        if (pixelSize < 1) continue;
        const float reach = pixelSize * 2;
        Color shown = color;
        if (!spans.empty()) {
            // the last span starting at or before its character
            const auto it = std::upper_bound(spans.begin(), spans.end(), g.cluster, [](std::uint32_t c, const ColorSpan& s) { return c < s.begin; });
            if (it != spans.begin() && g.cluster < (it - 1)->end)
                shown = (it - 1)->color;
        }
        // the pen on the target's pixels: to a quarter of a pixel across, on a whole pixel down (the baseline stays sharp)
        const Point pen = transform.map(origin + g.position) * pixelsPerDip;
        if (pen.x + reach < clipLeft || pen.x - reach > clipRight || pen.y + reach < clip.y * pixelsPerDip ||
            pen.y - reach > clip.bottom() * pixelsPerDip)
            continue;
        if (fields && pixelSize >= 5) {
            const float fieldScale = pixelSize / GlyphAtlas::fieldEm;
            // where it is, not moved to the pixels: a field is as sharp anywhere
            const GlyphAtlas::FieldGlyph& field = atlas.fieldGlyph(*g.font, g.glyph);
            if (field.rect.empty())
                continue;
            const Rect target{(pen.x + field.left * fieldScale) / pixelsPerDip, (pen.y - field.top * fieldScale) / pixelsPerDip,
                              field.rect.width * fieldScale / pixelsPerDip, field.rect.height * fieldScale / pixelsPerDip};
            const Rect uv{static_cast<float>(field.rect.x) / fieldSize.width, static_cast<float>(field.rect.y) / fieldSize.height,
                          static_cast<float>(field.rect.width) / fieldSize.width, static_cast<float>(field.rect.height) / fieldSize.height};
            painter.drawFieldMask(target, atlas.fieldTexture(), shown, uv, fieldRange);
            continue;
        }
        const float column = std::floor(pen.x);
        const int subpixel = std::min(3, static_cast<int>((pen.x - column) * 4));
        const GlyphAtlas::Glyph& image = atlas.glyph(*g.font, g.glyph, pixelSize, subpixel);
        if (image.rect.empty())
            continue;
        const float x = column + static_cast<float>(image.left);
        const float y = std::round(pen.y) - static_cast<float>(image.top);
        const Rect target{x / pixelsPerDip, y / pixelsPerDip, image.rect.width / pixelsPerDip, image.rect.height / pixelsPerDip};
        const Rect uv{static_cast<float>(image.rect.x) / atlasSize.width, static_cast<float>(image.rect.y) / atlasSize.height,
                      static_cast<float>(image.rect.width) / atlasSize.width,
                      static_cast<float>(image.rect.height) / atlasSize.height};
        painter.drawMask(target, atlas.texture(), shown, uv);
    }
}

void drawTextOnBrick(paint::Painter& painter, GlyphAtlas& atlas, const TextLayout& layout, const paint::Brick& brick, Point origin,
                     Color color) {
    if (color.a <= 0 || !atlas.hasFields())
        return;
    const PixelSize fieldSize = atlas.fieldAtlasSize();
    const Point range{GlyphAtlas::fieldRange / static_cast<float>(fieldSize.width), GlyphAtlas::fieldRange / static_cast<float>(fieldSize.height)};
    for (const PositionedGlyph& g : layout.glyphs()) {
        const float scale = g.size / GlyphAtlas::fieldEm;
        const GlyphAtlas::FieldGlyph& field = atlas.fieldGlyph(*g.font, g.glyph);
        if (field.rect.empty())
            continue;
        const Point pen = origin + g.position;
        const Rect rect{pen.x + field.left * scale, pen.y - field.top * scale, field.rect.width * scale, field.rect.height * scale};
        const Rect uv{static_cast<float>(field.rect.x) / fieldSize.width, static_cast<float>(field.rect.y) / fieldSize.height,
                      static_cast<float>(field.rect.width) / fieldSize.width, static_cast<float>(field.rect.height) / fieldSize.height};
        painter.drawBrickDecal(brick, rect, atlas.fieldTexture(), uv, range, color);
    }
}

} // namespace glw::text
