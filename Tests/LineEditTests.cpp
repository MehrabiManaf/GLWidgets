// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// The text field: typing, deleting, selecting, the clipboard, moving on the screen through Persian and English, an input
// method's composition, the mouse.
#include "Check.hpp"
#include "TestUi.hpp"
#include "../Library/Source/Platform/Sdl/KeyRepeatBatch.hpp"

#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <memory>
#include <string>

using namespace glw;
using platform::Key;
using platform::KeyModifiers;

namespace {

// A field filling a root of its own, with the focus.
struct Field {
    tests::FakeHost host;
    UiRoot root{tests::testContext(), &host};
    LineEdit* edit = nullptr;
    int changes = 0;
    std::string submitted;

    explicit Field(std::string text = {}) {
        auto e = std::make_unique<LineEdit>(LineEdit::Props{
            .text = std::move(text),
            .onChanged = [this](const std::string&) { ++changes; },
            .onSubmit = [this](const std::string& t) { submitted = t; },
        });
        edit = e.get();
        root.setSize({400, 40});
        root.setContent(std::move(e));
        root.layout();
        root.setFocus(edit);
    }

    void type(const std::string& text) { root.dispatch(platform::TextInput{1, text}); }
    void key(Key k, KeyModifiers m = KeyModifiers::None) { root.dispatch(platform::KeyChanged{1, k, m, true, false}); }
};

} // namespace

TEST(letterSpacingMovesTheInputAreaWithoutEditingText) {
    Field f("abc");
    f.key(Key::End);
    const auto before = f.host.inputArea.x;
    f.edit->setLetterSpacing(5);
    f.root.layout();
    CHECK(f.host.inputArea.x == before + 10);
    CHECK(f.changes == 0 && f.edit->caret() == 3);
    f.edit->setLetterSpacing(0);
    f.root.layout();
    CHECK(f.host.inputArea.x == before);
}

TEST(alignedInputKeepsItsCaretAndMouseInTheSamePlace) {
    Field f("سلام ");
    f.edit->setTextDirection(text::TextDirection::Auto);
    f.root.layout();
    f.key(Key::Home);
    CHECK(f.host.inputArea.x > 375);
    f.key(Key::End);
    CHECK(f.host.inputArea.x > 300 && f.host.inputArea.x < 375);
    f.edit->setTextAlignment(text::TextAlignment::Center);
    CHECK(f.host.inputArea.x > 140 && f.host.inputArea.x < 200);
    f.key(Key::Home);
    const auto x = f.host.inputArea.x;
    f.key(Key::End);
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 1, {x, 20}});
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 1, {x, 20}});
    CHECK(f.edit->caret() == 0);
    f.edit->setTextAlignment(text::TextAlignment::Left);
    CHECK(f.host.inputArea.x < 90);
    f.edit->setAlignment(Alignment::Stretch, Alignment::Stretch);
    f.root.setSize({400, 90});
    f.root.layout();
    CHECK(f.edit->size().height == 90);
    f.edit->setVerticalTextAlignment(text::VerticalAlignment::Top);
    const auto top = f.host.inputArea.y;
    f.edit->setVerticalTextAlignment(text::VerticalAlignment::Bottom);
    CHECK(f.host.inputArea.y > top + 25);
}

TEST(linuxKeyRepeatsDoNotReplayAStalledFrame) {
    platform::sdl::KeyRepeatBatch batch;
    CHECK(!batch.drop(1, 27, false, true));
    for (int i = 0; i < 9; ++i)
        CHECK(batch.drop(1, 27, true, true));
    // A real second press is independent, even within the same pump.
    CHECK(!batch.drop(1, 27, false, true));
    batch = {};
    CHECK(!batch.drop(1, 27, true, true));
    CHECK(batch.drop(1, 27, true, true));
    CHECK(!batch.drop(1, 28, true, true));
    CHECK(!batch.drop(2, 28, true, true));
    batch = {};
    CHECK(batch.drop(1, 27, true, false));
    CHECK(!batch.drop(1, 27, false, false));
}

TEST(typingAndDeleting) {
    Field f;
    CHECK(f.host.textInput);            // the focus starts text input
    f.type("سلام");
    f.type(" hi");
    CHECK(f.edit->text() == "سلام hi");
    CHECK(f.edit->caret() == f.edit->text().size());
    CHECK(f.changes == 2);
    f.key(Key::Backspace);
    CHECK(f.edit->text() == "سلام h");
    f.key(Key::Home);
    f.key(Key::Delete);
    CHECK(f.edit->text() == "لام h");   // a whole letter: two bytes
    f.key(Key::Enter);
    CHECK(f.submitted == "لام h");
    f.root.setFocus(nullptr);
    CHECK(!f.host.textInput);
}

TEST(deletingGraphemes) {
    Field f;
    f.type("ae\xCC\x81");       // a, then e with a combining acute accent
    f.key(Key::Backspace);
    CHECK(f.edit->text() == "a");       // the accent goes with its letter
}

TEST(selectionIsReplaced) {
    Field f("hello world");
    f.edit->select(0, 5);
    f.type("bye");
    CHECK(f.edit->text() == "bye world");
    CHECK(f.edit->caret() == 3 && f.edit->anchor() == 3);
}

TEST(maskedEditsKeepGraphemeOffsetsAndDoNotCopySecrets) {
    for (auto mode : {LineEdit::EchoMode::Password, LineEdit::EchoMode::NoEcho}) {
        Field f("a\u0301\u0633");
        f.edit->setEchoMode(mode);
        f.key(Key::Left);
        CHECK(f.edit->caret() == 3);
        f.key(Key::Backspace);
        CHECK(f.edit->text() == "\u0633");
        f.edit->selectAll();
        f.host.clipboard = "unchanged";
        f.key(Key::C, platform::shortcutModifier);
        f.key(Key::X, platform::shortcutModifier);
        CHECK(f.host.clipboard == "unchanged");
        CHECK(f.edit->text() == "\u0633");
        f.key(Key::Enter);
        CHECK(f.submitted == "\u0633");
    }
}

TEST(clipboard) {
    Field f("one two");
    f.key(Key::A, platform::shortcutModifier);
    CHECK(f.edit->selection() == std::pair<std::size_t, std::size_t>{0, 7});
    f.key(Key::C, platform::shortcutModifier);
    CHECK(f.host.clipboard == "one two");
    f.key(Key::X, platform::shortcutModifier);
    CHECK(f.edit->text().empty());
    f.host.clipboard = "a\r\nb";
    f.key(Key::V, platform::shortcutModifier);
    CHECK(f.edit->text() == "a b");     // one line
}

TEST(arrowsAndShift) {
    Field f("abc");
    f.key(Key::Home);
    CHECK(f.edit->caret() == 0);
    f.key(Key::Right);
    CHECK(f.edit->caret() == 1);
    f.key(Key::Right, KeyModifiers::Shift);
    CHECK(f.edit->caret() == 2 && f.edit->anchor() == 1);
    f.key(Key::Left);       // a selection collapses to its left side
    CHECK(f.edit->caret() == 1 && f.edit->anchor() == 1);
    f.key(Key::End);
    CHECK(f.edit->caret() == 3);
}

TEST(arrowsMoveOnTheScreenInPersian) {
    Field f("سلام");
    // the end of a right to left text is on the left: Right goes back into it, Left goes nowhere
    CHECK(f.edit->caret() == 8);
    f.key(Key::Left);
    CHECK(f.edit->caret() == 8);
    f.key(Key::Right);
    CHECK(f.edit->caret() == 6);
    f.key(Key::Home);
    f.key(Key::Left);
    CHECK(f.edit->caret() == 2);
}

TEST(words) {
    Field f("one two three");
    f.key(Key::Left, platform::wordModifier);
    CHECK(f.edit->caret() == 8);        // the start of "three"
    f.key(Key::End);
    f.key(Key::Backspace, platform::wordModifier);
    CHECK(f.edit->text() == "one two ");
}

TEST(inputMethodComposition) {
    Field f("x");
    f.root.dispatch(platform::TextComposition{1, "ab", 2, 0});
    CHECK(f.edit->text() == "x");       // composing: not typed yet
    f.key(Key::Backspace);              // the input method's
    CHECK(f.edit->text() == "x");
    f.type("AB");
    CHECK(f.edit->text() == "xAB");
}

TEST(clickPutsTheCaret) {
    Field f("hello world");
    const Point left = f.edit->mapToRoot({f.edit->padding().start + 1, f.edit->size().height / 2});
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 1, left});
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 1, left});
    CHECK(f.edit->caret() == 0);
    // a double click selects the word
    f.edit->setText("hello");
    f.root.layout();
    const Point inHello = f.edit->mapToRoot({f.edit->padding().start + 10, f.edit->size().height / 2});
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 2, inHello});
    f.root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 2, inHello});
    CHECK(f.edit->selection() == std::pair<std::size_t, std::size_t>{0, 5});
}

TEST(aFieldTakesOnlyWhatItAccepts) {
    Field f;
    f.edit->setAccepts([](std::string_view t) { return t.size() <= 4 && t.find(' ') == std::string_view::npos; });
    f.type("ab");
    f.type(" ");                        // refused: as it was
    CHECK(f.edit->text() == "ab" && f.changes == 1);
    f.type("cd");
    f.type("e");                        // too long
    CHECK(f.edit->text() == "abcd" && f.changes == 2);
    f.host.clipboard = "x y";
    f.edit->select(0, 2);
    f.key(Key::V, KeyModifiers::Control);   // a paste is checked too
    CHECK(f.edit->text() == "abcd");
    f.key(Key::Backspace);              // deleting the selection: taken
    CHECK(f.edit->text() == "cd");
    f.edit->setText("not checked");     // by the program: not checked
    CHECK(f.edit->text() == "not checked");
}
