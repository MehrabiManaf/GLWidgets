// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// The text layout with the default font: shaping, the order of mixed directions, line breaking, carets and selections.
#include "Check.hpp"

#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/GlyphAtlas.hpp>
#include <GLWidgets/Text/TextLayout.hpp>

#include <cmath>
#include <string>

using namespace glw;
using namespace glw::text;

namespace {

const FontLibrary& fonts() {
    static FontLibrary library;
    return library;
}

TextLayout layout(std::string s, TextOptions options = {}) {
    return TextLayout(std::move(s), TextStyle{{&fonts().defaultFont()}, 16}, options);
}

bool near(float a, float b) {
    return std::abs(a - b) < 0.01f;
}

// Every grapheme boundary: the caret there, hit in its middle, gives it back.
void checkCaretsRoundTrip(const TextLayout& t) {
    for (std::size_t o = 0;; o = t.nextOffset(o)) {
        const TextLayout::Caret c = t.caret(o);
        const std::size_t hit = t.hitTest({c.top.x, c.top.y + c.height / 2});
        if (!CHECK(hit == o))
            std::printf("      offset %zu came back as %zu\n", o, hit);
        if (o == t.text().size())
            break;
    }
}

} // namespace

TEST(whatNoFontOfATextHasIsShownInTheSystemsFont) {
    FontLibrary fonts;
    // Chinese: not in the default font; the system's (when it has one with it) does, looked for once
    const char32_t zhong = U'中';
    CHECK(!fonts.defaultFont().hasCharacter(zhong));
    const Font* system = fonts.fallbackFor(zhong, "zh");
#ifdef _WIN32
    CHECK(system != nullptr);           // (Windows has Chinese fonts: Microsoft YaHei, SimSun)
#endif
    if (system) {
        CHECK(system->hasCharacter(zhong) && fonts.fallbackFor(zhong) == system);
        // a layout of it: its glyph of that font, not the default's empty box
        const TextLayout layout("a\xE4\xB8\xAD", TextStyle{{&fonts.defaultFont()}, 14});
        bool fromSystem = false;
        for (const PositionedGlyph& g : layout.glyphs())
            fromSystem = fromSystem || (g.font == system && g.glyph != 0);
        CHECK(fromSystem);
    }
    // a character no font has (a private use one): none
    CHECK(fonts.fallbackFor(U'\U000F0000') == nullptr);
    // off: the system is not asked (a font already loaded may still have it)
    fonts.setSystemFallback(false);
    const Font* off = fonts.fallbackFor(U'क');         // Devanagari's ka
    CHECK(!off || off->hasCharacter(U'क'));
}

TEST(aGlyphsDistanceFieldIsInsideWhereItIs) {
    FontLibrary fonts;
    GlyphAtlas atlas(1, 256, 2, 256);
    CHECK(atlas.hasFields());
    // the letter l: a bar; the middle of its field inside it (the median of its channels past half), its corners out
    const TextLayout l("l", TextStyle{{&fonts.defaultFont()}, 14});
    const GlyphAtlas::FieldGlyph& field = atlas.fieldGlyph(fonts.defaultFont(), l.glyphs().front().glyph);
    CHECK(!field.rect.empty() && field.rect.width > 2 * GlyphAtlas::fieldRange && field.rect.height > 30);
    const auto median = [&](int x, int y) {
        const std::span<const std::byte> pixels = atlas.fieldPixels();
        const std::byte* p = &pixels[(static_cast<std::size_t>(field.rect.y + y) * atlas.fieldAtlasSize().width + field.rect.x + x) * 4];
        const int r = static_cast<int>(p[0]), g = static_cast<int>(p[1]), b = static_cast<int>(p[2]);
        return std::max(std::min(r, g), std::min(std::max(r, g), b));
    };
    CHECK(median(field.rect.width / 2, field.rect.height / 2) > 160);
    CHECK(median(0, 0) < 64 && median(field.rect.width - 1, field.rect.height - 1) < 64);
    // made once
    CHECK(&atlas.fieldGlyph(fonts.defaultFont(), l.glyphs().front().glyph) == &field);
    // a space: nothing to draw
    const TextLayout space(" ", TextStyle{{&fonts.defaultFont()}, 14});
    CHECK(atlas.fieldGlyph(fonts.defaultFont(), space.glyphs().front().glyph).rect.empty());
}

TEST(malformedUtf8IsSafeAndKeepsSourceOffsets) {
    std::string input("A\0B", 3);
    input += "\x80\xC0\x80\xE0\x80\x80\xED\xA0\x80\xF4\x90\x80\x80\xF8\xFE\xFF";
    input += "سلام\uFFFD";
    input += "\xF0\x9F";
    const TextLayout t = layout(input);
    CHECK(t.text() == input);
    CHECK(t.lines().size() == 1);
    CHECK(t.nextOffset(3) == 4 && t.nextOffset(4) == 5);
    CHECK(t.previousOffset(input.size()) == input.size() - 1);
    std::string binary;
    for (int i = 0; i < 256; ++i) binary += static_cast<char>(i);
    const auto wrapped = layout(binary, {.maxWidth = 100});
    CHECK(!wrapped.lines().empty() && wrapped.text() == binary);
    CHECK(!wrapped.selectionRects(0, binary.size()).empty());
}

TEST(letterSpacingIsBetweenClustersAndDropsAtLineBreaks) {
    const TextStyle style{{&fonts().defaultFont()}, 16, 1, 4};
    const auto normal = layout("xxxx");
    const TextLayout spaced("xxxx", style);
    CHECK(near(spaced.size().width, normal.size().width + 12));
    CHECK(near(spaced.caret(2).top.x, normal.caret(2).top.x + 8));
    checkCaretsRoundTrip(spaced);
    const auto selection = spaced.selectionRects(1, 3);
    CHECK(selection.size() == 1 && near(selection[0].width, spaced.caret(3).top.x - spaced.caret(1).top.x));
    const TextLayout pair("xx", style);
    const TextLayout wrapped("xxxx", style, {.maxWidth = pair.size().width + .1f});
    CHECK(wrapped.lines().size() == 2);
    for (const auto& line : wrapped.lines()) CHECK(near(line.width, pair.size().width));
    checkCaretsRoundTrip(wrapped);
    const TextLayout paragraph("xx  \nxx", style);
    for (const auto& line : paragraph.lines()) CHECK(near(line.width, pair.size().width));
    const TextLayout tight("iii", TextStyle{{&fonts().defaultFont()}, 16, 1, -30});
    CHECK(tight.size().width < layout("iii").size().width);
    checkCaretsRoundTrip(tight);
}

TEST(letterSpacingRespectsGraphemesAndJoinedScript) {
    const TextStyle style{{&fonts().defaultFont()}, 16, 1, 5};
    const std::string marked = "a\u0301b";
    const TextLayout accent(marked, style);
    CHECK(near(accent.size().width, layout(marked).size().width + 5));
    checkCaretsRoundTrip(accent);
    const std::string word = "فارسی";
    const auto natural = layout(word);
    const TextLayout joined(word, style);
    CHECK(near(joined.size().width, natural.size().width));
    if (CHECK(joined.glyphs().size() == natural.glyphs().size())) {
        for (std::size_t i = 0; i < joined.glyphs().size(); ++i) {
            CHECK(joined.glyphs()[i].glyph == natural.glyphs()[i].glyph);
            CHECK(near(joined.glyphs()[i].position.x, natural.glyphs()[i].position.x));
        }
    }
    const TextLayout mixed(word + " abc", style);
    CHECK(mixed.size().width >= layout(word + " abc").size().width + 9.99f);
    const TextLayout rtl("אבג", style);
    CHECK(near(rtl.size().width, layout("אבג").size().width + 10));
    checkCaretsRoundTrip(rtl);
}

TEST(latinLine) {
    const TextLayout t = layout("Hello world");
    CHECK(t.lines().size() == 1);
    CHECK(t.glyphs().size() == 11);
    CHECK(t.size().width > 0 && t.size().height > 0);
    CHECK(!t.lines()[0].rightToLeft);
    for (std::size_t i = 1; i < t.glyphs().size(); ++i) {
        CHECK(t.glyphs()[i].position.x > t.glyphs()[i - 1].position.x);
        CHECK(t.glyphs()[i].cluster > t.glyphs()[i - 1].cluster);
    }
}

TEST(persianIsRightToLeft) {
    const TextLayout t = layout("سلام دنیا");
    CHECK(t.lines().size() == 1);
    CHECK(t.lines()[0].rightToLeft);
    // the leftmost glyph is the last letter
    CHECK(t.glyphs().front().cluster > t.glyphs().back().cluster);
}

TEST(persianLettersJoin) {
    // سین alone and at the start of a word are different glyphs: the shaper chose the joining form
    const TextLayout alone = layout("س");
    const TextLayout word = layout("سلام");
    std::uint32_t initial = 0;
    for (const PositionedGlyph& g : word.glyphs()) {
        if (g.cluster == 0)
            initial = g.glyph;
    }
    CHECK(alone.glyphs().size() == 1);
    CHECK(initial != 0 && initial != alone.glyphs()[0].glyph);
}

TEST(mixedDirections) {
    // "سلام" bytes 0-7, a space, "hello" bytes 9-13, a space, "دنیا"
    const TextLayout t = layout("سلام hello دنیا");
    CHECK(t.lines()[0].rightToLeft);
    float helloRight = 0, salamLeft = 1e9f;
    std::uint32_t previousHello = 0;
    bool helloInOrder = true;
    for (const PositionedGlyph& g : t.glyphs()) {
        if (g.cluster >= 9 && g.cluster < 14) {
            helloInOrder = helloInOrder && g.cluster >= previousHello;
            previousHello = g.cluster;
            helloRight = std::max(helloRight, g.position.x);
        }
        if (g.cluster < 8)
            salamLeft = std::min(salamLeft, g.position.x);
    }
    CHECK(helloInOrder);                // left to right inside the right to left line
    CHECK(helloRight < salamLeft);      // the first word is on the right
}

TEST(wrappedLineStartingWithLatin) {
    // the second line starts with "hello": in a right to left paragraph, its first word is on the right
    const std::string s = "سلام دنیا دنیا hello سلام";
    const float limit = layout("سلام دنیا دنیا").size().width + 2;
    const TextLayout t = layout(s, {.maxWidth = limit});
    if (!CHECK(t.lines().size() == 2)) {
        for (const TextLine& l : t.lines())
            std::printf("      line [%zu, %zu) width %g of %g\n", l.begin, l.end, l.width, limit);
        return;
    }
    const TextLine& line = t.lines()[1];
    CHECK(line.rightToLeft);
    const std::size_t hello = s.find("hello");
    float helloLeft = 1e9f, persianRight = -1e9f;
    for (std::size_t g = line.firstGlyph; g < line.firstGlyph + line.glyphCount; ++g) {
        const PositionedGlyph& glyph = t.glyphs()[g];
        if (glyph.cluster >= hello && glyph.cluster < hello + 5)
            helloLeft = std::min(helloLeft, glyph.position.x);
        else if (glyph.cluster > hello + 5)
            persianRight = std::max(persianRight, glyph.position.x);
    }
    if (!CHECK(helloLeft > persianRight))
        std::printf("      hello starts at %g, the Persian word ends at %g\n", helloLeft, persianRight);
}

TEST(rightToLeftLinesStartOnTheRight) {
    // a paragraph of the demo, broken into several lines: on each, the words after the first are left of it
    const std::string s =
        "زبان فارسی از راست به چپ نوشته می‌شود و حروفش به هم می‌چسبند؛ شکل هر حرف به جایش در کلمه بستگی دارد. "
        "GLWidgets متن را با HarfBuzz شکل می‌دهد و با الگوریتم دوجهتهٔ یونیکد مرتب می‌کند، پس عددهایی مثل ۱۴۰۵ و 2026 "
        "و کلمه‌های انگلیسی مثل FlowGraph در جای درست خود می‌نشینند.";
    for (float width : {250.0f, 330.0f, 474.0f}) {
        const TextLayout t = layout(s, {.maxWidth = width});
        CHECK(t.lines().size() > 1);
        for (const TextLine& line : t.lines()) {
            CHECK(line.rightToLeft);
            const std::size_t space = s.find(' ', line.begin);
            float first = 0;
            for (std::size_t g = line.firstGlyph; g < line.firstGlyph + line.glyphCount; ++g) {
                if (t.glyphs()[g].cluster == line.begin)
                    first = t.glyphs()[g].position.x;
            }
            for (std::size_t g = line.firstGlyph; g < line.firstGlyph + line.glyphCount; ++g) {
                const PositionedGlyph& glyph = t.glyphs()[g];
                if (glyph.cluster > space && glyph.cluster < line.end && !CHECK(glyph.position.x < first)) {
                    std::printf("      line [%zu, %zu): %zu is at %g, the first character at %g\n", line.begin, line.end,
                                std::size_t(glyph.cluster), glyph.position.x, first);
                    break;
                }
            }
        }
    }
}

TEST(lineBreaking) {
    const std::string s = "one two three four five six seven";
    const float limit = layout("one two three").size().width + 1;
    const TextLayout t = layout(s, {.maxWidth = limit});
    CHECK(t.lines().size() >= 3);
    std::size_t next = 0;
    for (const TextLine& line : t.lines()) {
        CHECK(line.begin == next);      // the lines cover the text, one after the other
        CHECK(line.width <= limit + 0.01f);
        next = line.end;
    }
    CHECK(next == s.size());
    CHECK(t.lines()[0].end == 14);      // "one two three " - the space hangs at the end of the line
}

TEST(longWordIsBroken) {
    const TextLayout t = layout("abcdefghijklmnopqrstuvwxyz", {.maxWidth = 40});
    CHECK(t.lines().size() > 2);
    for (const TextLine& line : t.lines())
        CHECK(line.end > line.begin);
}

TEST(paragraphs) {
    const TextLayout t = layout("a\nb\r\nc\n");
    CHECK(t.lines().size() == 4);       // the last one empty, after the last line feed
    CHECK(t.lines()[1].begin == 2 && t.lines()[1].end == 3);
    CHECK(t.lines()[2].begin == 5);
    CHECK(t.lines()[3].begin == 7 && t.lines()[3].end == 7);
    CHECK(t.lines()[3].top > t.lines()[2].top);
}

TEST(caretsLeftToRight) {
    const TextLayout t = layout("Hello world");
    const TextLine& line = t.lines()[0];
    CHECK(near(t.caret(0).top.x, line.left));
    CHECK(near(t.caret(t.text().size()).top.x, line.left + line.width));
    checkCaretsRoundTrip(t);
}

TEST(caretsRightToLeft) {
    const TextLayout t = layout("سلام دنیا");
    const TextLine& line = t.lines()[0];
    CHECK(near(t.caret(0).top.x, line.left + line.width));     // the first letter is on the right
    CHECK(near(t.caret(t.text().size()).top.x, line.left));
    checkCaretsRoundTrip(t);
}

TEST(graphemes) {
    const TextLayout t = layout("e\xCC\x81x");      // e, a combining acute accent (2 bytes), x
    CHECK(t.nextOffset(0) == 3);
    CHECK(t.previousOffset(3) == 0);
    CHECK(t.nextOffset(3) == 4);
    CHECK(t.nextOffset(4) == 4);
    CHECK(t.previousOffset(0) == 0);
}

TEST(selectionOfAWholeLine) {
    for (const char* s : {"Hello world", "سلام hello دنیا"}) {
        const TextLayout t = layout(s);
        const auto rects = t.selectionRects(0, t.text().size());
        CHECK(rects.size() == 1);       // the pieces of the runs, next to each other, are one
        CHECK(near(rects[0].width, t.lines()[0].width));
    }
}

TEST(selectionAcrossDirections) {
    // the end of "hello" and the start of "دنیا": two pieces apart on the line
    const TextLayout t = layout("سلام hello دنیا");
    const auto rects = t.selectionRects(12, 19);
    CHECK(rects.size() == 2);
}

TEST(alignment) {
    const TextLayout center = layout("Hello", {.maxWidth = 500, .alignment = TextAlignment::Center});
    const TextLine& line = center.lines()[0];
    CHECK(near(line.left, (500 - line.width) / 2));
    const TextLayout end = layout("Hello", {.maxWidth = 500, .alignment = TextAlignment::End});
    CHECK(near(end.lines()[0].left + end.lines()[0].width, 500));
    const TextLayout persian = layout("سلام", {.maxWidth = 500});     // Start is on the right
    CHECK(near(persian.lines()[0].left + persian.lines()[0].width, 500));
}

TEST(emptyText) {
    const TextLayout t = layout("");
    CHECK(t.lines().size() == 1);
    CHECK(t.glyphs().empty());
    CHECK(t.hitTest({10, 5}) == 0);
    CHECK(t.caret(0).height > 0);
}

TEST(aLineOfLatinIsCenteredByItsLetters) {
    // the default font (Vazirmatn) has room below for Persian: Latin letters' middle is above its height's
    const FontMetrics m = fonts().defaultFont().metrics(16);
    CHECK(m.capHeight > m.xHeight && m.xHeight > 0 && m.capHeight < m.ascent);
    const TextLayout latin = layout("Open");
    const float expected = (m.xHeight + m.capHeight) / 4 - (m.ascent - m.descent) / 2;
    CHECK(expected > 0.5f && std::abs(latin.opticalOffset() - expected) < 0.01f);
    // a line with Persian: the font's height is centered on it already; and a text of several lines is not centered
    CHECK(layout("سلام").opticalOffset() == 0);
    CHECK(layout("Script ۱ سلام").opticalOffset() == 0);
    CHECK(layout("one\ntwo").opticalOffset() == 0);
}
