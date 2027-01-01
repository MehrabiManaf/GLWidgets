// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// Text edits: typing, Enter keeping the indent, Tab indenting, Backspace in the indent, lines joined; undo and redo (what
// is typed one character after the other undone as one); the caret moved by the keys and the mouse; the clipboard; a
// million lines laid out as far as they show; a log appended to, following its end; C++ highlighted, comments over lines.
#include "Check.hpp"
#include "TestUi.hpp"

#include <GLWidgets/Paint/DrawList.hpp>
#include <GLWidgets/Widgets/Action.hpp>
#include <GLWidgets/Widgets/Highlighter.hpp>
#include <GLWidgets/Widgets/TextEdit.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace glw;

namespace {

struct Edited {
    tests::FakeHost host;
    UiRoot root{tests::testContext(), &host};
    TextEdit* edit = nullptr;

    explicit Edited(std::string_view text = "") {
        auto made = std::make_unique<TextEdit>();
        edit = made.get();
        edit->setText(text);
        root.setSize({600, 400});
        root.setContent(std::move(made));
        root.layout();
        edit->focus();
    }
    void key(platform::Key k, platform::KeyModifiers m = platform::KeyModifiers::None) {
        root.dispatch(platform::KeyChanged{1, k, m, true, false});
        root.layout();
    }
    void type(const std::string& text) {
        root.dispatch(platform::TextInput{1, text});
        root.layout();
    }
    void click(Point at, int clicks = 1) {
        root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, clicks, at});
        root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, clicks, at});
    }
};

constexpr auto shortcut = platform::shortcutModifier;
constexpr auto word = platform::wordModifier;
constexpr auto shift = platform::KeyModifiers::Shift;

} // namespace

TEST(letterSpacingReflowsStyledTextAndPreservesSelection) {
    Edited e;
    auto& edit = *e.edit;
    edit.setLineNumbers(false);
    edit.setWrap(true);
    edit.appendBlock("abc", {.size = 19});
    edit.appendBlock("defghij\nnext");
    edit.select({0, 1}, {0, 4});
    e.root.setSize({145, 300});
    e.root.layout();
    const auto before = edit.pointOf({1, 0}).y;
    edit.setLetterSpacing(16);
    e.root.layout();
    CHECK(edit.pointOf({1, 0}).y > before);
    CHECK(edit.text(edit.selection()) == "bcd");
    CHECK(edit.positionAt(edit.pointOf({0, 7})) == (TextPosition{0, 7}));
    edit.setLetterSpacing(0);
    e.root.layout();
    CHECK(edit.pointOf({1, 0}).y == before);
}

TEST(lineSpacingKeepsScrolledTextAndWrappedHitTestingAligned) {
    Edited e;
    auto& edit = *e.edit;
    edit.setLineNumbers(true);
    std::string lines;
    for (int i = 0; i < 120; ++i) lines += "sample\n";
    edit.setText(lines);
    e.root.layout();
    edit.setVerticalOffset(40 * edit.lineHeight());
    const auto top = edit.pointOf({40, 0});
    const auto normal = edit.lineHeight();
    edit.setLineSpacing(2);
    e.root.layout();
    CHECK(edit.lineHeight() >= 2 * normal - 1);
    CHECK(edit.pointOf({40, 0}).y == top.y);
    CHECK(edit.positionAt({top.x, top.y + 1.5f * edit.lineHeight()}) == (TextPosition{41, 0}));
    CHECK(!edit.canUndo());

    edit.setText("");
    edit.setWrap(true);
    edit.appendBlock("Big ", {.size = 32});
    edit.appendBlock("several words on multiple rows\nnext");
    edit.select({0, 1}, {0, 3});
    e.root.setSize({170, 400});
    e.root.layout();
    const auto expanded = edit.pointOf({1, 0}).y - edit.pointOf({0, 0}).y;
    edit.setLineSpacing(1);
    e.root.layout();
    const auto compact = edit.pointOf({1, 0}).y - edit.pointOf({0, 0}).y;
    CHECK(compact > edit.lineHeight() * 2);
    CHECK(std::abs(expanded - compact * 2) <= 1);
    CHECK(edit.text(edit.selection()) == "ig");
    CHECK(edit.positionAt(edit.pointOf({0, 20})) == (TextPosition{0, 20}));
}

TEST(inlineBlocksReflowAndKeepFormattingAcrossEdits) {
    Edited e;
    const TextBlockStyle emphasis{.foreground = Color{1, 0, 0}, .background = Color{0, 1, 0, .5f},
                                  .size = 36, .underline = true};
    auto& edit = *e.edit;
    edit.setWrap(true);
    edit.appendBlock("A ");
    edit.appendBlock("BIG sample with many words to wrap", emphasis);
    edit.appendBlock(" tail");
    const auto before = edit.text();
    const TextPosition last{0, before.size()};
    e.root.setSize({180, 220});
    e.root.layout();
    CHECK(edit.lineCount() == 1);
    CHECK(edit.pointOf(last).y > edit.pointOf({0, 0}).y + edit.lineHeight());
    CHECK(edit.positionAt(edit.pointOf({0, 3})) == (TextPosition{0, 3}));
    CHECK(edit.blockStyleAt({0, 2}) == emphasis && edit.blockStyleAt({0, 1}) == TextBlockStyle{});
    CHECK(edit.blockStyleAt({0, before.size() - 1}) == TextBlockStyle{});
    edit.select({0, 3}, {0, 3});
    e.key(platform::Key::Down);
    CHECK(edit.caret().line == 0 && edit.caret().column > 3 && edit.caret().column < before.size());
    edit.replace({{0, 1}, {0, 4}}, "x\ny");
    CHECK(edit.blockStyleAt({1, 1}) == emphasis);
    edit.undo();
    CHECK(edit.text() == before && edit.blockStyleAt({0, 2}) == emphasis);
    edit.redo();
    CHECK(edit.blockStyleAt({1, 1}) == emphasis);
    edit.setBlockStyle({{1, 1}, {1, 3}}, {});
    CHECK(edit.blockStyleAt({1, 1}) == TextBlockStyle{} && edit.blockStyleAt({1, 3}) == emphasis);
    edit.undo();
    CHECK(edit.blockStyleAt({1, 1}) == emphasis);
    edit.setMaximumLineCount(1);
    CHECK(edit.lineCount() == 1 && edit.blockStyleAt({0, 1}) == emphasis);
    edit.setText("reset");
    CHECK(edit.blockStyleAt({0, 1}) == TextBlockStyle{});
}

TEST(styledDocumentKeepsOtherAttributesAndUndoesFormattingTogether) {
    Edited e;
    auto& edit = *e.edit;
    const TextBlockStyle title{.size = 24, .face = std::make_shared<text::FontSpec>(text::FontSpec{.bold = true})};
    edit.setStyledText("آhi\nx!", {{{{0, 0}, {0, 1}}, title}, {{{0, 0}, {0, 3}}, title},
                                {{{0, 2}, {0, 4}}, title}, {{{1, 0}, {1, 2}}, {.underline = true}}});
    CHECK(edit.styledBlocks().size() == 2 && !edit.canUndo());
    int formatted = 0, changed = 0;
    edit.setOnFormattingChanged([&] { ++formatted; });
    edit.setOnChanged([&] { ++changed; });
    edit.select({1, 1}, {0, 2});
    const Color green{0, 1, 0};
    edit.formatBlocks(edit.selection(), [&](TextBlockStyle& s) { s.foreground = green; });
    CHECK(formatted == 1 && changed == 0 && edit.hasSelection());
    CHECK(edit.blockStyleAt({0, 0}) == title && edit.blockStyleAt({0, 2}).face == title.face);
    CHECK(edit.blockStyleAt({0, 3}).foreground == green && edit.blockStyleAt({1, 0}).underline);
    CHECK(!edit.blockStyleAt({1, 1}).foreground);
    edit.undo();
    CHECK(!edit.canUndo() && edit.blockStyleAt({0, 2}) == title && !edit.blockStyleAt({1, 0}).foreground);
    edit.redo();
    CHECK(edit.blockStyleAt({1, 0}).foreground == green && formatted == 3 && changed == 0);
    edit.formatBlocks(edit.selection(), [&](TextBlockStyle& s) { s.foreground = green; });
    CHECK(formatted == 3);
}

TEST(clipboardKeepsClippedBlocksAcrossEditorsAndUndo) {
    const TextBlockStyle first{.foreground = Color{1, 0, 0}, .background = Color{0, 1, 0, .5f},
                               .font = &tests::testContext().fonts.defaultFont(), .size = 24, .underline = true};
    const TextBlockStyle last{.size = 18, .strikeout = true};
    Edited target;
    {
        Edited source("skip\n");
        source.edit->appendBlock("aسلام\nb", first);
        source.edit->appendBlock(" - ");
        source.edit->appendBlock("123", last);
        source.edit->select({2, 6}, {1, 1});
        source.key(platform::Key::X, shortcut);
        CHECK(source.host.clipboard == "سلام\nb - 12");
        CHECK(source.edit->text() == "skip\na3");
        CHECK(source.edit->blockStyleAt({1, 1}) == last);
        source.edit->undo();
        CHECK(source.edit->text() == "skip\naسلام\nb - 123");
        CHECK(source.edit->blockStyleAt({2, 0}) == first);
        // Share the clipboard with another window, then destroy the source.
        target.host.clipboard = source.host.clipboard;
        target.host.styles = source.host.styles;
    }
    auto& edit = *target.edit;
    const TextBlockStyle old{.size = 30};
    edit.appendBlock(">>old!", old);
    edit.select({0, 2}, {0, 5});
    int changed = 0;
    edit.setOnChanged([&] { ++changed; });
    target.key(platform::Key::V, shortcut);
    CHECK(changed == 1 && edit.text() == ">>سلام\nb - 12!");
    CHECK(edit.blockStyleAt({0, 1}) == old && edit.blockStyleAt({0, 2}) == first);
    CHECK(edit.blockStyleAt({1, 0}) == first && edit.blockStyleAt({1, 1}) == TextBlockStyle{});
    CHECK(edit.blockStyleAt({1, 4}) == last && edit.blockStyleAt({1, 6}) == old);
    edit.undo();
    CHECK(edit.text() == ">>old!" && edit.blockStyleAt({0, 3}) == old);
    CHECK(edit.text(edit.selection()) == "old");
    edit.redo();
    CHECK(edit.text() == ">>سلام\nb - 12!" && edit.blockStyleAt({1, 5}) == last);
}

TEST(clipboardUsesOnlyStylesOfTheCurrentCopy) {
    Edited e;
    const TextBlockStyle style{.underline = true};
    auto& edit = *e.edit;
    edit.appendBlock("a\nb", style);
    edit.selectAll();
    edit.setReadOnly(true);
    edit.copy();
    edit.paste();
    CHECK(edit.hasSelection() && edit.text() == "a\nb");
    edit.setReadOnly(false);
    edit.setText("");
    e.host.clipboard = "a\r\nb";
    edit.paste();
    CHECK(edit.blockStyleAt({1, 0}) == style);
    e.host.clipboard = "different";
    edit.paste();
    CHECK(edit.blockStyleAt({1, 1}) == TextBlockStyle{});
    e.host.setClipboardText("a\nb");
    edit.setText("");
    edit.paste();
    CHECK(edit.text() == "a\nb" && edit.blockStyleAt({0, 0}) == TextBlockStyle{});
    edit.selectAll();
    e.host.setClipboardText("");
    edit.paste();
    CHECK(edit.text() == "a\nb" && edit.hasSelection());
}

TEST(textIsTypedAndUndoneByWhatWasTypedTogether) {
    Edited e("ab\ncd");
    CHECK(e.edit->lineCount() == 2 && e.edit->line(1) == "cd");
    e.edit->select({0, 1}, {0, 1});
    e.type("X");
    e.type("Y");
    CHECK(e.edit->text() == "aXYb\ncd" && e.edit->caret() == (TextPosition{0, 3}));
    // the two characters undone as one; done again
    e.key(platform::Key::Z, shortcut);
    CHECK(e.edit->text() == "ab\ncd" && e.edit->caret() == (TextPosition{0, 1}));
    e.key(platform::Key::Y, shortcut);
    CHECK(e.edit->text() == "aXYb\ncd");
    // Delete at a line's end joins it with the next; Backspace at a line's start joins it with the one before
    e.key(platform::Key::End);
    e.key(platform::Key::Delete);
    CHECK(e.edit->text() == "aXYbcd" && e.edit->lineCount() == 1 && e.edit->caret() == (TextPosition{0, 4}));
    e.key(platform::Key::End);
    e.type("\r\nz");                                        // typed line ends: \n
    CHECK(e.edit->text() == "aXYbcd\nz");
    e.key(platform::Key::Home);
    e.key(platform::Key::Backspace);
    CHECK(e.edit->text() == "aXYbcdz");
    // over a selection: replaced
    e.edit->select({0, 0}, {0, 3});
    e.type("Q");
    CHECK(e.edit->text() == "Qbcdz");
    CHECK(e.edit->canUndo() && !e.edit->canRedo());
}

TEST(enterKeepsTheIndentAndTabIndents) {
    Edited e("    if (x)");
    e.key(platform::Key::End);
    e.key(platform::Key::Enter);
    CHECK(e.edit->text() == "    if (x)\n    " && e.edit->caret() == (TextPosition{1, 4}));
    // Tab: to the next stop; Backspace in the indent: back to the stop before
    e.key(platform::Key::Tab);
    CHECK(e.edit->line(1) == "        ");
    e.type("y");
    e.key(platform::Key::Home);
    e.key(platform::Key::Backspace);
    CHECK(e.edit->line(1) == "    y");
    // lines selected: indented and unindented together, undone as one
    e.edit->select({0, 2}, {1, 1});
    e.key(platform::Key::Tab);
    CHECK(e.edit->line(0) == "        if (x)" && e.edit->line(1) == "        y");
    e.key(platform::Key::Tab, shift);
    e.key(platform::Key::Tab, shift);
    CHECK(e.edit->line(0) == "if (x)" && e.edit->line(1) == "y");
    e.key(platform::Key::Z, shortcut);
    CHECK(e.edit->line(0) == "    if (x)");
}

TEST(theCaretMovesByTheKeysAndTheMouse) {
    Edited e("int count = 42;\n    return count;\nx");
    // by words
    e.key(platform::Key::Right, word);
    CHECK(e.edit->caret() == (TextPosition{0, 3}));
    e.key(platform::Key::Right, word);
    CHECK(e.edit->caret() == (TextPosition{0, 9}));
    e.key(platform::Key::Left, word);
    CHECK(e.edit->caret() == (TextPosition{0, 4}));
    // Home: the first character that is not a space, then the start
    e.key(platform::Key::Down);
    e.key(platform::Key::Home);
    CHECK(e.edit->caret() == (TextPosition{1, 4}));
    e.key(platform::Key::Home);
    CHECK(e.edit->caret() == (TextPosition{1, 0}));
    // Shift: selected; Ctrl+End, Ctrl+Home
    e.key(platform::Key::End, shift);
    CHECK(e.edit->hasSelection() && e.edit->text(e.edit->selection()) == "    return count;");
    e.key(platform::Key::End, shortcut);
    CHECK(e.edit->caret() == (TextPosition{2, 1}) && !e.edit->hasSelection());
    e.key(platform::Key::Home, shortcut);
    CHECK(e.edit->caret() == (TextPosition{}));
    // the mouse: where a position shows is where a click puts the caret; a double click, a word
    const Point at = e.edit->mapToRoot(e.edit->pointOf({1, 7}));
    e.click({at.x + 1, at.y + 4});
    CHECK(e.edit->caret() == (TextPosition{1, 7}));
    e.click({at.x + 1, at.y + 4}, 2);
    CHECK(e.edit->text(e.edit->selection()) == "return");
    // the clipboard
    e.key(platform::Key::C, shortcut);
    CHECK(e.host.clipboard == "return");
    e.key(platform::Key::End, shortcut);
    e.key(platform::Key::V, shortcut);
    CHECK(e.edit->line(2) == "xreturn");
}

// Framed: drawn as a field, its text inside the frame (where a click puts the caret too); its current line not lit at will.
TEST(aFramedTextEditHasItsTextInsideItsFrame) {
    Edited e("first\nsecond");
    const Point flat = e.edit->pointOf({1, 2});
    e.edit->setFramed(true);
    e.edit->setCurrentLineHighlighted(false);
    e.root.layout();
    CHECK(e.edit->framed() && !e.edit->currentLineHighlighted());
    const Point inside = e.edit->pointOf({1, 2});
    CHECK(inside.x > flat.x && inside.y > flat.y);
    const Point at = e.edit->mapToRoot(inside);
    e.click({at.x + 1, at.y + 4});
    CHECK(e.edit->caret() == (TextPosition{1, 2}));
    paint::DrawList list;
    e.root.paint(list);
    // flat again: where it was
    e.edit->setFramed(false);
    e.root.layout();
    const Point back = e.edit->pointOf({1, 2});
    CHECK(back.x == flat.x && back.y == flat.y);
}

TEST(aMillionLinesAreLaidOutAsFarAsTheyShow) {
    std::string big;
    for (int i = 0; i < 1'000'000; ++i)
        big += "line " + std::to_string(i) + "\n";
    Edited e(big);
    CHECK(e.edit->lineCount() == 1'000'001);
    paint::DrawList list;
    e.root.paint(list);
    const auto [first, last] = e.edit->shownLines();
    CHECK(first == 0 && last > 10 && last < 40);
    CHECK(e.edit->laidOutLines() <= last - first + 2);
    // the middle: shown there, not much more kept
    e.edit->select({500'000, 0}, {500'000, 0});
    e.root.paint(list);
    const auto [from, to] = e.edit->shownLines();
    CHECK(from <= 500'000 && to > 500'000);
    CHECK(e.edit->laidOutLines() < 120);
    // to the end, typing there
    e.key(platform::Key::End, shortcut);
    e.type("end");
    CHECK(e.edit->line(1'000'000) == "end");
}

TEST(aLogFollowsItsEndWhileItIsThere) {
    Edited e;
    e.edit->setReadOnly(true);
    for (int i = 0; i < 100; ++i)
        e.edit->append("message " + std::to_string(i));
    e.root.layout();
    CHECK(e.edit->lineCount() == 100 && e.edit->line(0) == "message 0");
    CHECK(e.edit->verticalOffset() > 0 && e.edit->shownLines().second == 100);
    // read only: typing does nothing
    e.type("x");
    CHECK(e.edit->line(99) == "message 99");
    // scrolled up: it stays there as lines come
    e.edit->setVerticalOffset(0);
    e.edit->append("more");
    e.root.layout();
    CHECK(e.edit->verticalOffset() == 0 && e.edit->lineCount() == 101);
}

TEST(disabledLogUndoDoesNotReachDocumentShortcuts) {
    Edited e("output");
    e.edit->setReadOnly(true);
    e.edit->setUndoEnabled(false);
    int triggers = 0;
    std::vector<std::shared_ptr<Action>> actions;
    for (auto key : {Shortcut{platform::Key::Z, shortcut}, Shortcut{platform::Key::Y, shortcut},
                     Shortcut{platform::Key::Z, shortcut | shift}}) {
        auto action = std::make_shared<Action>("Document", [&] { ++triggers; });
        action->setShortcut(key);
        actions.push_back(action);
    }
    e.root.addShortcuts(&e, actions);
    for (const auto& action : actions) e.key(action->shortcut().key, action->shortcut().modifiers);
    e.key(platform::Key::A, shortcut);
    e.key(platform::Key::C, shortcut);
    CHECK(triggers == 0 && e.host.clipboard == "output");
    e.root.setFocus(nullptr);
    for (const auto& action : actions) e.key(action->shortcut().key, action->shortcut().modifiers);
    CHECK(triggers == 3);
}

TEST(editorUsesParagraphDirectionAndAlignmentForCaretAndHitTesting) {
    Edited e("Hello\nسلام\n\n123");
    auto& edit = *e.edit;
    edit.setLineNumbers(false);
    edit.setTextDirection(text::TextDirection::Auto);
    e.root.layout();
    const auto left = edit.pointOf({0, 0});
    const auto right = edit.pointOf({1, 0});
    CHECK(left.x < 15 && right.x > 580);
    CHECK(edit.positionAt(right) == (TextPosition{1, 0}));
    edit.select({1, 0}, {1, 0});
    e.key(platform::Key::Left);
    CHECK(edit.caret() == (TextPosition{1, 2}) && edit.pointOf(edit.caret()).x < right.x);
    e.key(platform::Key::Right);
    CHECK(edit.caret() == (TextPosition{1, 0}));
    edit.setTextAlignment(text::TextAlignment::Center);
    e.root.layout();
    CHECK(edit.pointOf({0, 0}).x > 240 && edit.pointOf({0, 0}).x < 300);
    CHECK(edit.positionAt(edit.pointOf({1, 2})) == (TextPosition{1, 2}));
    edit.setTextDirection(text::TextDirection::RightToLeft);
    edit.setTextAlignment(text::TextAlignment::Start);
    e.root.setSize({320, 180});
    e.root.layout();
    CHECK(edit.pointOf({2, 0}).x > 300 && edit.pointOf({3, 0}).x > 250);
    edit.select({3, 0}, {3, 0});
    e.key(platform::Key::Left);
    CHECK(edit.caret() == (TextPosition{3, 0})); // a numeric run is LTR even in an RTL paragraph
    edit.setVerticalTextAlignment(text::VerticalAlignment::Bottom);
    const auto bottom = edit.pointOf({3, 1});
    CHECK(bottom.y > 130 && edit.positionAt(bottom) == (TextPosition{3, 1}));
    edit.setVerticalTextAlignment(text::VerticalAlignment::Center);
    CHECK(edit.pointOf({3, 1}).y < bottom.y);
    edit.setVerticalTextAlignment(text::VerticalAlignment::Top);
    edit.setTextAlignment(text::TextAlignment::End);
    edit.setWrap(true);
    e.root.layout();
    CHECK(edit.pointOf({0, 0}).x < 15 && edit.pointOf({1, 0}).x < 100);
    edit.setText("سلام سلام سلام سلام سلام سلام سلام سلام سلام");
    edit.setTextAlignment(text::TextAlignment::Start);
    e.root.setSize({145, 180});
    e.root.layout();
    const auto point = edit.pointOf({0, edit.line(0).size()});
    CHECK(point.y > 0 && point.x > 20);
    CHECK(edit.positionAt(point) == (TextPosition{0, edit.line(0).size()}));
}

TEST(logBatchesKeepTheNewestLinesWithoutRecordingUndo) {
    Edited e;
    auto& log = *e.edit;
    log.append("old");
    log.append("discarded");
    log.undo();
    CHECK(log.canUndo() && log.canRedo());
    log.setReadOnly(true);
    log.setUndoEnabled(false);
    CHECK(!log.canUndo() && !log.canRedo());
    log.setMaximumLineCount(3);
    int changes = 0;
    log.setOnChanged([&] { ++changes; });
    const TextEdit::AppendLine batch[] = {{"first", LineTone::Muted}, {"last\r\nwarning", LineTone::Warning},
                                         {"error", LineTone::Error}};
    log.appendLines(batch);
    CHECK(changes == 1 && log.text() == "last\nwarning\nerror");
    CHECK(log.lineTone(0) == LineTone::Warning && log.lineTone(2) == LineTone::Error);
    CHECK(!log.canUndo() && !log.canRedo());
    log.select({1, 2}, {2, 3});
    log.append("tail");
    CHECK(log.text(log.selection()) == "rning\nerr");
    log.appendLines({});
    CHECK(changes == 2 && log.lineTone(1) == LineTone::Error);
    log.append("first\r\nsecond\rthird\nlast\ntail", LineTone::Muted);
    CHECK(log.text() == "third\nlast\ntail" && log.lineTone(0) == LineTone::Muted);
    log.setMaximumLineCount(1);
    CHECK(log.text() == "tail" && !log.hasSelection());
    log.setMaximumLineCount(0);
    log.setUndoEnabled(true);
    log.appendLines(batch);
    CHECK(log.lineCount() == 5);
    log.undo();
    CHECK(log.text() == "tail");
}

TEST(textLimitsKeepCompleteUtf8CharactersAndClearInvalidUndo) {
    Edited e("first\nlast");
    auto& log = *e.edit;
    log.setMaximumTextBytes(5);
    CHECK(log.text() == "last");
    log.append("سلام");
    CHECK(log.text() == "ام" && !log.canUndo());
    log.setText("a\r\nb\r\nc");
    CHECK(log.text() == "a\nb\nc");
    log.replace({{2, 0}, {2, 1}}, "xyz");
    CHECK(log.text() == "b\nxyz" && log.caret() == (TextPosition{1, 3}));
    log.setMaximumTextBytes(0);
    log.append("longer than five");
    CHECK(log.lineCount() == 3 && log.canUndo());
}

TEST(aLogPreservesWhitespaceAndBlankEntriesAcrossBatches) {
    Edited e;
    auto& log = *e.edit;
    log.setUndoEnabled(false);
    log.setMaximumLineCount(5);
    log.append("");
    log.append("  \tfirst  ");
    const TextEdit::AppendLine batch[] = {{"\tsecond \r\n"}, {" "}};
    log.appendLines(batch);
    CHECK(log.text() == "\n  \tfirst  \n\tsecond \n\n ");
    log.append("tail  ");
    CHECK(log.text() == "  \tfirst  \n\tsecond \n\n \ntail  ");
    log.setText("");
    log.append("   ");
    CHECK(log.text() == "   ");
}

TEST(aBoundedLogKeepsTheScrolledTextAndFollowsItsEnd) {
    Edited e;
    auto& log = *e.edit;
    log.setUndoEnabled(false);
    log.setMaximumLineCount(60);
    for (int i = 0; i < 80; ++i) log.append(std::to_string(i));
    e.root.layout();
    CHECK(log.shownLines().second == 60 && log.line(0) == "20");
    log.setVerticalOffset(10 * log.lineHeight());
    const auto top = log.line(log.shownLines().first);
    log.append("80\n81");
    e.root.layout();
    CHECK(log.line(log.shownLines().first) == top);
    CHECK(log.lineCount() == 60 && !log.canUndo());
}

// The lines of a log keep their tones as lines come, go or change around them.
TEST(aLogsLinesKeepTheirTones) {
    Edited e;
    e.edit->setReadOnly(true);
    e.edit->append("--- running ---", LineTone::Muted);
    e.edit->append("Error: two\nlines", LineTone::Error);
    e.edit->append("plain");
    CHECK(e.edit->lineCount() == 4);
    CHECK(e.edit->lineTone(0) == LineTone::Muted && e.edit->lineTone(1) == LineTone::Error && e.edit->lineTone(2) == LineTone::Error);
    CHECK(e.edit->lineTone(3) == LineTone::Normal);
    // a line taken out before them: they move with their lines
    e.edit->replace({{0, 0}, {1, 0}}, "");
    CHECK(e.edit->lineCount() == 3 && e.edit->line(0) == "Error: two" && e.edit->lineTone(0) == LineTone::Error);
    CHECK(e.edit->lineTone(2) == LineTone::Normal);
    // a new text: none
    e.edit->setText("a\nb");
    CHECK(e.edit->lineTone(0) == LineTone::Normal && e.edit->lineTone(1) == LineTone::Normal);
    // painted in the theme's colors (it lays them out)
    e.edit->append("Warning: w", LineTone::Warning);
    e.root.layout();
    CHECK(e.edit->lineTone(2) == LineTone::Warning);
}

// Its menu: Copy and Select All read only (Cut and Paste too, editable), and what the application adds to it.
TEST(aTextEditsMenuCopiesSelectsAndTakesTheApplicationsItems) {
    Edited e;
    e.edit->setReadOnly(true);
    e.edit->append("one");
    e.edit->append("two");
    bool cleared = false;
    std::size_t shown = 0;
    e.edit->setOnContextMenu([&](std::vector<MenuItem>& items) {
        shown = items.size();
        items.push_back({.text = LocalizedText("Clear"), .onTriggered = [&] { cleared = true; }});
    });
    const auto menu = [&](std::initializer_list<platform::Key> keys) {
        e.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Right, true, 1, {40, 10}});
        e.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Right, false, 1, {40, 10}});
        const auto open = e.host.open();
        if (open.empty())
            return false;
        for (const platform::Key k : keys)
            open[0]->root.dispatch(platform::KeyChanged{1, k, platform::KeyModifiers::None, true, false});
        return true;
    };
    // read only: Copy (nothing selected: off), a separator, Select All
    CHECK(menu({platform::Key::Down, platform::Key::Enter}) && shown == 3);
    CHECK(e.edit->hasSelection());
    CHECK(menu({platform::Key::Down, platform::Key::Enter}) && e.host.clipboard == "one\ntwo");
    CHECK(menu({platform::Key::Down, platform::Key::Down, platform::Key::Down, platform::Key::Enter}) && cleared);
}

TEST(cppIsHighlightedCommentsGoingOverLines) {
    const CppHighlighter cpp;
    std::vector<TokenSpan> spans;
    CHECK(cpp.highlight("int x = 42; // the answer", 0, spans) == 0);
    CHECK(spans.size() == 3);
    CHECK(spans[0].kind == TokenKind::Type && spans[0].begin == 0 && spans[0].end == 3);
    CHECK(spans[1].kind == TokenKind::Number && spans[1].begin == 8 && spans[1].end == 10);
    CHECK(spans[2].kind == TokenKind::Comment && spans[2].begin == 12);
    spans.clear();
    CHECK(cpp.highlight("return f(\"a \\\" b\"); /* goes", 0, spans) == 1);
    CHECK(spans[0].kind == TokenKind::Keyword && spans[1].kind == TokenKind::Function && spans[2].kind == TokenKind::String);
    CHECK(spans[2].end == 17 && spans[3].kind == TokenKind::Comment);
    spans.clear();
    CHECK(cpp.highlight("on */ if", 1, spans) == 0);
    CHECK(spans[0].kind == TokenKind::Comment && spans[0].end == 5 && spans[1].kind == TokenKind::Keyword);
    spans.clear();
    CHECK(cpp.highlight("#include <vector> // here", 0, spans) == 0);
    CHECK(spans[0].kind == TokenKind::Preprocessor && spans[1].kind == TokenKind::Comment);
}
