// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// A text of many lines, edited or only read: code (with line numbers, a highlighter, a monospace font), a log appended to,
// a field of several lines. Plain unwrapped logs lay out only visible lines. Optional wrapping and inline styles
// keep cumulative logical line heights, with glyphs cached near the viewport. A soft wrap never inserts a newline.
//
// The default is left to right for code. Auto chooses a direction for each paragraph.
// Positions are lines and bytes in them (UTF-8). The caret moves by graphemes.
//
// The keys: arrows (with the word modifier: by words; Up and Down keep the column they started from), Home (to the first
// character that is not a space, then the line's start), End, Page Up / Down, Ctrl+Home / End; Shift extends the
// selection. Enter keeps the line's indent; Tab indents the lines selected (or types spaces), Shift+Tab unindents them;
// Backspace and Delete (by words with the modifier); Ctrl+A, C, X, V, Z, Y (and Shift+Ctrl+Z). The mouse: a click puts the
// caret, a drag selects, a double click selects a word, a triple one a line; the wheel scrolls (across with Shift).
#include <GLWidgets/Export.hpp>
#include <GLWidgets/Text/DrawText.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Highlighter.hpp>
#include <GLWidgets/Widgets/Menu.hpp>
#include <GLWidgets/Widgets/ScrollBar.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace glw::text {
class Font;
struct FontSpec;
class TextLayout;
} // namespace glw::text

namespace glw {

struct TextClipboard;

// A place in a text: a line and a byte offset in it.
struct TextPosition {
    std::size_t line = 0;
    std::size_t column = 0;
    friend auto operator<=>(const TextPosition&, const TextPosition&) = default;
};

struct TextRange {
    TextPosition from;
    TextPosition to;
    bool empty() const { return from == to; }
};

// What a line of a log is (TextEdit::append): drawn in the theme's color for it (TextEditStyle), whatever colors it.
enum class LineTone : std::uint8_t {
    Normal,
    Muted,
    Success,
    Warning,
    Error,
};

struct TextBlockStyle {
    std::optional<Color> foreground, background;
    const text::Font* font = nullptr; // owned by the application's font library
    float size = 0;                   // zero inherits the editor's size
    bool underline = false, strikeout = false;
    // Optional portable face for documents created before mounting. Size and decorations use the fields above.
    std::shared_ptr<const text::FontSpec> face;
    friend bool operator==(const TextBlockStyle&, const TextBlockStyle&) = default;
};

class GLW_EXPORT TextEdit : public Widget {
public:
    TextEdit();
    ~TextEdit() override;

    // ---- the text ----

    // Its text, lines separated by \n (\r\n and \r read as \n). Undo forgets.
    void setText(std::string_view text);
    struct Block { TextRange range; TextBlockStyle style; };
    // Load sorted, disjoint ranges in the normalized document without adding undo steps.
    void setStyledText(std::string_view text, std::vector<Block> blocks);
    std::span<const Block> styledBlocks() const { return blocks_; }
    std::string text() const;
    std::size_t lineCount() const { return lines_.size(); }
    const std::string& line(std::size_t index) const { return lines_[index]; }
    std::string text(const TextRange& range) const;
    // `range` replaced by `text` (undone as one edit): where the text put ends.
    TextPosition replace(const TextRange& range, std::string_view text);
    // At its end, on lines of their own after what is there (a log), of `tone` (its errors red, say: in the theme's colors
    // as it changes); it stays scrolled to its end when it was there. An edit keeps the tones of the lines it does not
    // add (those it adds, an undo or a redo too, are Normal).
    void append(std::string_view text, LineTone tone = LineTone::Normal);
    // Continue the last logical line. Only explicit newlines add logical lines.
    void appendBlock(std::string_view text, const TextBlockStyle& style = {});
    void setBlockStyle(TextRange range, const TextBlockStyle& style);
    // Edit independent attributes of all runs, including gaps, in one undo step.
    void formatBlocks(TextRange range, const std::function<void(TextBlockStyle&)>& change);
    void setOnFormattingChanged(std::function<void()> handler) { onFormattingChanged_ = std::move(handler); }
    TextBlockStyle blockStyleAt(TextPosition position) const;
    void setWrap(bool wrap);
    // Multiplier of each visual line's natural height, including soft wraps.
    void setLineSpacing(float multiplier);
    float lineSpacing() const { return lineSpacing_; }
    bool wrap() const { return wrap_; }
    void setTextAlignment(text::TextAlignment alignment);
    text::TextAlignment textAlignment() const { return alignment_; }
    void setVerticalTextAlignment(text::VerticalAlignment alignment);
    text::VerticalAlignment verticalTextAlignment() const { return vertical_; }
    void setTextDirection(std::optional<text::TextDirection> direction);
    void setLetterSpacing(float spacing);
    float letterSpacing() const { return letterSpacing_; }
    std::optional<text::TextDirection> textDirection() const { return direction_; }
    void setOnCaretChanged(std::function<void(TextPosition)> handler) {
        reportedCaret_ = caret_;
        onCaretChanged_ = std::move(handler);
    }
    struct AppendLine {
        std::string_view text;
        LineTone tone = LineTone::Normal;
    };
    // Each entry can span several lines. One notification and one undo step per batch.
    void appendLines(std::span<const AppendLine> lines);

    // Zero means unlimited. Discarding old lines clears undo history. Byte counts include
    // line separators. A single oversized line keeps the UTF-8 suffix that fits.
    void setMaximumLineCount(std::size_t count);
    std::size_t maximumLineCount() const { return maximumLines_; }
    void setMaximumTextBytes(std::size_t bytes);
    std::size_t maximumTextBytes() const { return maximumBytes_; }
    LineTone lineTone(std::size_t line) const { return line < tones_.size() ? tones_[line] : LineTone::Normal; }
    // Called after it changed (by the user or by the calls above but setText).
    void setOnChanged(std::function<void()> handler) { onChanged_ = std::move(handler); }

    // ---- the caret and the selection ----

    TextPosition caret() const { return caret_; }
    TextRange selection() const;            // in order
    bool hasSelection() const { return anchor_ != caret_; }
    // The caret at `caret`, the selection from `anchor` (the caret's place: none), scrolled to it.
    void select(TextPosition anchor, TextPosition caret);
    void selectAll();
    // TextEdits in the same application also exchange inline styles. The system clipboard stays plain text.
    void cut();
    // Its menu (the right button): Cut, Copy, Paste (Copy alone, read only), Select All. `handler` may change its items
    // before it shows - their icons, items of its own (a log's Clear).
    void setOnContextMenu(std::function<void(std::vector<MenuItem>& items)> handler) { onContextMenu_ = std::move(handler); }
    void copy();
    void paste();

    // ---- undo ----

    // Disabling undo clears both histories. Read-only mode is independent of this setting.
    void setUndoEnabled(bool enabled);
    bool undoEnabled() const { return undoEnabled_; }
    void undo();
    void redo();
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }

    // ---- how it shows ----

    // Read only: no caret, no edits by the user (selected and copied still); what calls replace and append still edits it.
    void setReadOnly(bool readOnly);
    bool readOnly() const { return readOnly_; }
    // Line numbers in a gutter at its start (on by default).
    void setLineNumbers(bool shown);
    // The line of the caret lit behind (on by default: code); off, a field of a few lines of text (a form's).
    void setCurrentLineHighlighted(bool highlighted);
    bool currentLineHighlighted() const { return currentLine_; }
    // Drawn as a field of the theme (its LineEditStyle: sunken, its border, corners and focus ring, its background as it is
    // hovered, focused or disabled), its text inside: a form's field of several lines. Off by default: a code editor's
    // flat area.
    void setFramed(bool framed);
    bool framed() const { return framed_; }
    // What colors it (none by default).
    void setHighlighter(std::unique_ptr<Highlighter> highlighter);
    // The fonts of its text, tried in order for each character (a monospace font for code); the default font is tried
    // after them. None: the default font.
    void setFonts(std::vector<const text::Font*> fonts);

    // ---- scrolling ----

    // Dips scrolled from the top / from the start: set at once (what follows the caret), or eased there (the wheel).
    double verticalOffset() const { return offsetY_; }
    float horizontalOffset() const { return offsetX_; }
    void setVerticalOffset(double offset);
    // Share vertical scrolling in DIPs between editors with matching row heights.
    class ScrollGroup {
        friend class TextEdit;
        std::vector<TextEdit*> editors_;
        bool syncing_ = false;
    public:
        ScrollGroup() = default;
        ScrollGroup(const ScrollGroup&) = delete;
        ScrollGroup& operator=(const ScrollGroup&) = delete;
    };
    void setScrollGroup(std::shared_ptr<ScrollGroup> group);
    void setHorizontalOffset(float offset);
    void scrollSmoothly(double vertical, float horizontal, bool aimed = false);
    // Scrolled as little as it takes for `position` to show.
    void scrollTo(TextPosition position);
    float lineHeight() const { return lineHeight_; }
    // The lines that show now: [first, last).
    std::pair<std::size_t, std::size_t> shownLines() const;
    // The lines laid out and kept (those that showed lately).
    std::size_t laidOutLines() const { return cache_.size(); }
    // Where the text of a position is (its coordinates: the caret's top), and what position is at a point.
    Point pointOf(TextPosition position);
    TextPosition positionAt(Point point);

    const TextEditStyle& style() const;

protected:
    Size measureContent(Size available) override;
    void arrangeContent(const Rect& content) override;
    void paint(PaintContext& context) override;
    void paintOver(PaintContext& context) override;
    Rect childrenClip() const override { return text_; }
    std::optional<platform::Cursor> cursorAt(Point point) const override;
    void onHoverChanged(bool hovered) override;
    void onMouse(MouseEvent& event) override;
    void onKey(KeyEvent& event) override;
    void onText(TextEvent& event) override;
    void onFocusChanged(bool focused) override;
    void onRootChanged() override;
    void onStyleChanged() override;

private:
    // A line laid out, with its colors.
    struct Laid {
        std::unique_ptr<text::TextLayout> layout;
        std::vector<text::ColorSpan> colors;
        struct Decoration { Rect rect; Color color; };
        std::vector<Decoration> backgrounds, marks;
    };
    void applyFormatting(TextRange range, std::vector<Block> blocks);
    // An edit, as undo does it again: `inserted` put at `at` where `removed` was.
    struct Edit {
        TextPosition at;
        std::string removed;
        std::string inserted;
        std::vector<Block> insertedStyles, removedStyles;
        std::optional<TextPosition> styleEnd{}; // formatting only, leaves the text and line tones untouched
    };
    struct Step {                           // what one undo takes back
        std::vector<Edit> edits;
        TextPosition anchorBefore, caretBefore, anchorAfter, caretAfter;
        bool typing = false;                // characters typed one after the other: one step
    };

    // The text changed: the lines from `line` on are laid out and highlighted again, `count` lines more (less) than
    // before.
    TextPosition apply(Edit& edit);
    void spliceStyles(TextPosition from, TextPosition end, TextPosition after, Edit& edit);
    void notifyCaret();
    TextPosition endOf(TextPosition at, std::string_view text) const;
    void changed(std::size_t line, std::ptrdiff_t linesAdded);
    bool trimText();
    void record(Step step);
    void edit(const TextRange& range, std::string_view text, bool typing, const TextClipboard* clip = nullptr);
    void typed(std::string_view text);

    const Laid& laid(std::size_t line);
    void highlightTo(std::size_t line);     // the states of the lines before it known
    void trimCache();
    std::vector<const text::Font*> fonts() const;
    void measureLine();
    std::unique_ptr<text::TextLayout> makeLayout(std::size_t line) const;
    void reflow();
    double lineTop(std::size_t line) const;
    std::size_t lineAt(double y) const;
    float caretHeight();

    // moving
    TextPosition clamped(TextPosition p) const;
    TextPosition nextPosition(TextPosition p, bool byWord);
    TextPosition previousPosition(TextPosition p, bool byWord);
    TextPosition vertical(TextPosition p, std::ptrdiff_t lines);
    TextPosition home(TextPosition p) const;
    void moveTo(TextPosition p, bool extend, bool keepColumn = false);
    TextRange wordAt(TextPosition p) const;
    void indent(bool out);

    // geometry
    float gutterWidth() const;
    double maximumOffsetY() const;
    float maximumOffsetX() const;
    std::size_t pageLines() const;
    // Its bars where they are, as it is laid out and scrolled.
    void placeBars();
    void restartBlink();
    void updateInputArea();

    std::deque<std::string> lines_{std::string()};
    std::deque<LineTone> tones_{LineTone::Normal};     // each line's (append)
    TextPosition caret_, anchor_;
    TextPosition reportedCaret_;
    std::function<void(TextPosition)> onCaretChanged_;
    std::vector<Block> blocks_;
    bool wrap_ = false;
    float lineSpacing_ = 1;
    float wrapWidth_ = 0;
    text::TextAlignment alignment_ = text::TextAlignment::Start;
    std::optional<text::TextDirection> direction_;
    float letterSpacing_ = 0;
    float alignmentWidth_ = 0;
    text::VerticalAlignment vertical_ = text::VerticalAlignment::Top;
    float documentTop() const;
    std::vector<double> tops_; // prefix heights only for wrapped or styled documents
    std::optional<float> column_;           // where Up and Down keep the caret (dips from the text's start)
    std::vector<Step> undo_, redo_;
    bool undoEnabled_ = true;
    bool appendedEmptyLine_ = false;  // a blank log entry is different from an empty document
    std::size_t maximumLines_ = 0, maximumBytes_ = 0, textBytes_ = 0;
    std::function<void()> onChanged_;
    std::function<void()> onFormattingChanged_;
    std::shared_ptr<ScrollGroup> scrollGroup_;
    std::function<void(std::vector<MenuItem>&)> onContextMenu_;
    void showMenu(Point at);                // its menu, at `at`

    bool readOnly_ = false;
    bool lineNumbers_ = true;
    bool currentLine_ = true;
    bool framed_ = false;
    ColorTransition frameBorder_{[this] { invalidatePaint(); }};
    ColorTransition frameGlow_{[this] { invalidatePaint(); }};
    std::unique_ptr<Highlighter> highlighter_;
    std::vector<int> states_;               // the highlighter's state at each line's start, known up to statesKnown_
    std::size_t statesKnown_ = 0;
    std::vector<const text::Font*> fonts_;

    std::unordered_map<std::size_t, Laid> cache_;
    float lineHeight_ = 18;
    float baseline_ = 14;
    float digitWidth_ = 8;
    float widest_ = 0;                      // of the lines laid out so far

    Rect area_;                             // its content rectangle
    Rect text_;                             // where the lines show: less the gutter and the bar
    double offsetY_ = 0;
    float offsetX_ = 0;
    void showY(double offset);
    void showX(float offset);
    // the caret as it shows, in the text's coordinates: gliding from where it was to where it is
    Point caretFrom_;
    Point caretTo_;
    bool caretPlaced_ = false;
    Animation caretGlide_{[this] { invalidatePaint(); }};
    SmoothScroll smoothY_{[this](double offset) { showY(offset); }};
    SmoothScroll smoothX_{[this](double offset) { showX(static_cast<float>(offset)); }};
    bool showBar_ = false;                  // down
    bool showAcross_ = false;               // across: a line longer than shows
    ScrollBar bar_{Orientation::Vertical,
                   [this](double offset, bool eased) {
                       if (eased)
                           scrollSmoothly(offset, static_cast<float>(smoothX_.target(offsetX_)));
                       else
                           setVerticalOffset(offset);
                   },
                   [this] { invalidatePaint(); }};
    ScrollBar barAcross_{Orientation::Horizontal,
                         [this](double offset, bool eased) {
                             if (eased)
                                 scrollSmoothly(smoothY_.target(offsetY_), static_cast<float>(offset));
                             else
                                 setHorizontalOffset(static_cast<float>(offset));
                         },
                         [this] { invalidatePaint(); }};
    bool selecting_ = false;
    int clicks_ = 1;                        // how the drag selects: characters, words, lines

    Timer blink_;
    bool caretShown_ = true;
    int blinks_ = 0;
};

} // namespace glw
