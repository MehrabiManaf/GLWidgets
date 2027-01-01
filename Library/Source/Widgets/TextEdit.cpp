// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/TextEdit.hpp>

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Bevel.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>

namespace glw {

struct TextClipboard {
    std::string text;
    const text::FontLibrary* fonts;
    TextPosition origin;
    std::vector<TextEdit::Block> blocks;
};

namespace {

constexpr float gutterPad = 12;         // on each side of the line numbers
constexpr float textPad = 6;            // between the gutter and the text
constexpr int wheelLines = 3;
constexpr std::size_t keptAround = 200; // lines laid out kept past those that show, when there are many

bool wordChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           static_cast<unsigned char>(c) >= 0x80;
}

bool space(char c) {
    return c == ' ' || c == '\t';
}

// The lines of a text, at \n, \r\n and \r: a line at a time, not a character.
std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> lines;
    lines.reserve(static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1);
    std::size_t at = 0;
    for (;;) {
        const std::size_t end = text.find_first_of("\r\n", at);
        if (end == std::string_view::npos) {
            lines.emplace_back(text.substr(at));
            return lines;
        }
        lines.emplace_back(text.substr(at, end - at));
        at = end + (text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n' ? 2 : 1);
    }
}

std::string joined(const auto& lines) {
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0)
            out += '\n';
        out += lines[i];
    }
    return out;
}

// The text with its line ends as \n only.
std::string normalized(std::string_view text) {
    return joined(splitLines(text));
}

std::size_t leadingSpaces(const std::string& line) {
    std::size_t n = 0;
    while (n < line.size() && space(line[n]))
        ++n;
    return n;
}

} // namespace

TextEdit::TextEdit() {
    setFocusable(true);
    setClipsChildren(true);
    setLayoutDirection(LayoutDirection::LeftToRight);       // code reads so, whatever the language around it
}

TextEdit::~TextEdit() {
    setScrollGroup({});
}

const TextEditStyle& TextEdit::style() const {
    if (const UiContext* ui = context())
        return ui->theme.textEdit;
    static const TextEditStyle unstyled = Theme::dark().textEdit;
    return unstyled;
}

// ---- the text ----

void TextEdit::setText(std::string_view text) {
    setStyledText(text, {});
}

void TextEdit::setStyledText(std::string_view text, std::vector<Block> blocks) {
    setVerticalOffset(0);
    auto rows = splitLines(text);
    lines_.assign(std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
    TextPosition previous{};
    const auto valid = [this](TextPosition p) {
        return p == clamped(p) && (p.column == lines_[p.line].size() ||
               (static_cast<unsigned char>(lines_[p.line][p.column]) & 0xc0) != 0x80);
    };
    std::erase_if(blocks, [&](const Block& block) {
        const auto [from, to] = block.range;
        if (from < previous || from >= to || !valid(from) || !valid(to) ||
            block.style == TextBlockStyle{}) return true;
        previous = to;
        return false;
    });
    blocks_ = std::move(blocks);
    appendedEmptyLine_ = false;
    textBytes_ = lines_.size() - 1;
    for (const auto& line : lines_) textBytes_ += line.size();
    tones_.assign(lines_.size(), LineTone::Normal);
    caret_ = anchor_ = {};
    column_.reset();
    undo_.clear();
    redo_.clear();
    smoothX_.stop();
    offsetX_ = 0;
    trimText();
    changed(0, 1);          // every line again
    notifyCaret();
    invalidateLayout();
}

std::string TextEdit::text() const {
    return joined(lines_);
}

std::string TextEdit::text(const TextRange& range) const {
    const TextPosition from = clamped(std::min(range.from, range.to)), to = clamped(std::max(range.from, range.to));
    if (from.line == to.line)
        return lines_[from.line].substr(from.column, to.column - from.column);
    std::string out = lines_[from.line].substr(from.column);
    for (std::size_t l = from.line + 1; l < to.line; ++l)
        out += '\n' + lines_[l];
    out += '\n' + lines_[to.line].substr(0, to.column);
    return out;
}

TextPosition TextEdit::endOf(TextPosition at, std::string_view text) const {
    const std::size_t breaks = static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
    if (breaks == 0)
        return {at.line, at.column + text.size()};
    return {at.line + breaks, text.size() - text.rfind('\n') - 1};
}

void TextEdit::notifyCaret() {
    if (reportedCaret_ == caret_) return;
    reportedCaret_ = caret_;
    if (onCaretChanged_) onCaretChanged_(caret_);
}

TextBlockStyle TextEdit::blockStyleAt(TextPosition position) const {
    const auto it = std::lower_bound(blocks_.begin(), blocks_.end(), position,
        [](const Block& block, TextPosition p) { return block.range.to <= p; });
    return it != blocks_.end() && it->range.from <= position ? it->style : TextBlockStyle{};
}

// Keep unchanged prefixes and suffixes in place. The undo record owns only
// formatting in the replaced range, even for a long sequence of inline appends.
void TextEdit::spliceStyles(TextPosition from, TextPosition end, TextPosition after, Edit& edit) {
    edit.removedStyles.clear();
    const auto first = std::lower_bound(blocks_.begin(), blocks_.end(), from,
        [](const Block& b, TextPosition p) { return b.range.to <= p; });
    if (first == blocks_.end()) {
        blocks_.insert(blocks_.end(), edit.insertedStyles.begin(), edit.insertedStyles.end());
        return;
    }
    auto shift = [end, after](TextPosition p) {
        if (p.line == end.line) p.column = after.column + (p.column - end.column);
        p.line = after.line + (p.line - end.line);
        return p;
    };
    auto last = first;
    std::vector<Block> replacement;
    if (first->range.from < from) replacement.push_back({{first->range.from, from}, first->style});
    replacement.insert(replacement.end(), edit.insertedStyles.begin(), edit.insertedStyles.end());
    for (; last != blocks_.end() && last->range.from < end; ++last) {
        auto a = std::max(from, last->range.from), b = std::min(end, last->range.to);
        if (a < b) edit.removedStyles.push_back({{a, b}, last->style});
        if (last->range.to > end) replacement.push_back({{after, shift(last->range.to)}, last->style});
    }
    for (auto it = last; it != blocks_.end(); ++it) {
        if (end == after || (after.line == end.line && it->range.from.line > end.line)) break;
        it->range = {shift(it->range.from), shift(it->range.to)};
    }
    auto pos = blocks_.erase(first, last);
    blocks_.insert(pos, replacement.begin(), replacement.end());
}

void TextEdit::appendBlock(std::string_view text, const TextBlockStyle& style) {
    if (text.empty()) return;
    const bool follow = offsetY_ >= maximumOffsetY() - 0.5;
    Edit edit{{lines_.size() - 1, lines_.back().size()}, {}, normalized(text), {}, {}};
    if (style != TextBlockStyle{}) edit.insertedStyles.push_back({{edit.at, endOf(edit.at, edit.inserted)}, style});
    apply(edit);
    Step step{.anchorBefore = anchor_, .caretBefore = caret_, .anchorAfter = anchor_, .caretAfter = caret_};
    step.edits.push_back(std::move(edit));
    record(std::move(step));
    if (follow) setVerticalOffset(maximumOffsetY());
    if (onChanged_) onChanged_();
}

void TextEdit::setBlockStyle(TextRange range, const TextBlockStyle& style) {
    auto from = clamped(std::min(range.from, range.to)), to = clamped(std::max(range.from, range.to));
    if (from == to) return;
    std::vector<Block> blocks;
    if (style != TextBlockStyle{}) blocks.push_back({{from, to}, style});
    applyFormatting({from, to}, std::move(blocks));
}

void TextEdit::formatBlocks(TextRange range, const std::function<void(TextBlockStyle&)>& change) {
    const auto from = clamped(std::min(range.from, range.to)), to = clamped(std::max(range.from, range.to));
    if (from == to || !change) return;
    auto at = from;
    std::vector<Block> result;
    bool changed = false;
    const auto append = [&](TextPosition end, const TextBlockStyle& original) {
        if (at >= end) return;
        auto style = original;
        change(style);
        changed |= style != original;
        if (style != TextBlockStyle{}) {
            if (!result.empty() && result.back().range.to == at && result.back().style == style)
                result.back().range.to = end;
            else result.push_back({{at, end}, std::move(style)});
        }
        at = end;
    };
    auto it = std::lower_bound(blocks_.begin(), blocks_.end(), from,
        [](const Block& b, TextPosition p) { return b.range.to <= p; });
    for (; it != blocks_.end() && it->range.from < to; ++it) {
        append(it->range.from, {});
        append(std::min(to, it->range.to), it->style);
    }
    append(to, {});
    if (changed) applyFormatting({from, to}, std::move(result));
}

void TextEdit::applyFormatting(TextRange range, std::vector<Block> blocks) {
    Edit edit{.at = range.from, .insertedStyles = std::move(blocks), .styleEnd = range.to};
    apply(edit);
    Step step{.anchorBefore = anchor_, .caretBefore = caret_, .anchorAfter = anchor_, .caretAfter = caret_};
    step.edits.push_back(std::move(edit));
    record(std::move(step));
    if (onFormattingChanged_) onFormattingChanged_();
}

TextPosition TextEdit::apply(Edit& edit) {
    if (edit.styleEnd) {
        spliceStyles(edit.at, *edit.styleEnd, *edit.styleEnd, edit);
        for (auto it = cache_.begin(); it != cache_.end();) {
            if (it->first >= edit.at.line && it->first <= edit.styleEnd->line) it = cache_.erase(it);
            else ++it;
        }
        if (tops_.size() > edit.at.line + 1) tops_.resize(edit.at.line + 1);
        reflow();
        invalidateLayout();
        invalidatePaint();
        return *edit.styleEnd;
    }
    appendedEmptyLine_ = false;
    const TextPosition end = endOf(edit.at, edit.removed);
    std::vector<std::string> put = splitLines(edit.inserted);
    const std::string prefix = lines_[edit.at.line].substr(0, edit.at.column);
    const std::string suffix = lines_[end.line].substr(end.column);
    const TextPosition after{edit.at.line + put.size() - 1, (put.size() == 1 ? edit.at.column : 0) + put.back().size()};
    if (!blocks_.empty() || !edit.insertedStyles.empty()) spliceStyles(edit.at, end, after, edit);
    // the tone of the line it starts on: its own, or the one its text comes from when all of it is what came after the edit
    const LineTone firstTone = prefix.empty() && put.size() == 1 && put.front().empty() ? lineTone(end.line) : lineTone(edit.at.line);
    put.front() = prefix + put.front();
    put.back() += suffix;
    const std::size_t removedLines = end.line - edit.at.line + 1;
    const std::ptrdiff_t added = static_cast<std::ptrdiff_t>(put.size()) - static_cast<std::ptrdiff_t>(removedLines);
    // the lines in place: as many as there were, then those more inserted or those less erased
    const std::size_t common = std::min(put.size(), removedLines);
    for (std::size_t i = 0; i < common; ++i)
        lines_[edit.at.line + i] = std::move(put[i]);
    const auto first = static_cast<std::ptrdiff_t>(edit.at.line + common);
    if (added > 0) {
        lines_.insert(lines_.begin() + first, std::make_move_iterator(put.begin() + static_cast<std::ptrdiff_t>(common)),
                      std::make_move_iterator(put.end()));
        tones_.insert(tones_.begin() + first, static_cast<std::size_t>(added), LineTone::Normal);
    } else if (added < 0) {
        lines_.erase(lines_.begin() + first, lines_.begin() + static_cast<std::ptrdiff_t>(edit.at.line + removedLines));
        tones_.erase(tones_.begin() + first, tones_.begin() + static_cast<std::ptrdiff_t>(edit.at.line + removedLines));
    }
    tones_[edit.at.line] = firstTone;
    textBytes_ -= edit.removed.size();
    textBytes_ += edit.inserted.size();
    if (removedLines > 1 && added == 0) cache_.clear();
    changed(edit.at.line, added);
    return after;
}

void TextEdit::changed(std::size_t line, std::ptrdiff_t linesAdded) {
    if (tops_.size() > line + 1) tops_.resize(line + 1);
    // laid out again: that line, every one after it when lines came or went (they moved)
    if (linesAdded != 0) {
        cache_.clear();
        widest_ = 0;
    } else {
        cache_.erase(line);
        // colored from the state the line before leaves: those after it, maybe otherwise now
        if (highlighter_) {
            for (auto it = cache_.begin(); it != cache_.end();) {
                if (it->first > line)
                    it = cache_.erase(it);
                else
                    ++it;
            }
        }
    }
    statesKnown_ = std::min(statesKnown_, line + 1);
    if (highlighter_ && states_.size() != lines_.size())
        states_.resize(lines_.size(), 0);
    reflow();
    invalidateLayout();
}

void TextEdit::setUndoEnabled(bool enabled) {
    undoEnabled_ = enabled;
    if (!enabled) {
        std::vector<Step>().swap(undo_);
        std::vector<Step>().swap(redo_);
    }
}

void TextEdit::setMaximumLineCount(std::size_t count) {
    maximumLines_ = count;
    if (trimText() && onChanged_) onChanged_();
}

void TextEdit::setMaximumTextBytes(std::size_t bytes) {
    maximumBytes_ = bytes;
    if (trimText() && onChanged_) onChanged_();
}

bool TextEdit::trimText() {
    std::size_t drop = 0;
    while (drop + 1 < lines_.size() &&
           ((maximumLines_ && lines_.size() - drop > maximumLines_) || (maximumBytes_ && textBytes_ > maximumBytes_))) {
        textBytes_ -= lines_[drop].size() + 1;
        ++drop;
    }
    std::size_t skip = 0;
    if (maximumBytes_ && textBytes_ > maximumBytes_) {
        auto& last = lines_.back();
        skip = last.size() - maximumBytes_;
        while (skip < last.size() && (static_cast<unsigned char>(last[skip]) & 0xc0) == 0x80) ++skip;
        last = last.substr(skip);
        textBytes_ = last.size();
    }
    if (!drop && !skip) return false;
    const auto lostHeight = lineTop(drop);
    if (!blocks_.empty()) {
        Edit trim{};
        spliceStyles({}, {drop, skip}, {}, trim);
    }
    const auto removed = static_cast<std::ptrdiff_t>(drop);
    lines_.erase(lines_.begin(), lines_.begin() + removed);
    tones_.erase(tones_.begin(), tones_.begin() + removed);
    const auto shift = [drop, skip](TextPosition p) {
        if (p.line < drop) return TextPosition{};
        p.line -= drop;
        p.column -= std::min(p.column, skip);
        return p;
    };
    anchor_ = shift(anchor_);
    caret_ = shift(caret_);
    column_.reset();
    undo_.clear();
    redo_.clear();
    statesKnown_ = 0;
    changed(0, -removed);
    setVerticalOffset(offsetY_ - lostHeight);
    notifyCaret();
    return true;
}

void TextEdit::record(Step step) {
    if (trimText() || !undoEnabled_) return;
    redo_.clear();
    // characters typed one after the other on a line: one step
    if (step.typing && !undo_.empty() && undo_.back().typing && undo_.back().edits.size() == 1 && step.edits.size() == 1) {
        Edit& last = undo_.back().edits.front();
        const Edit& now = step.edits.front();
        if (now.removed.empty() && last.removed.empty() && endOf(last.at, last.inserted) == now.at) {
            last.inserted += now.inserted;
            undo_.back().anchorAfter = step.anchorAfter;
            undo_.back().caretAfter = step.caretAfter;
            return;
        }
    }
    undo_.push_back(std::move(step));
}

void TextEdit::edit(const TextRange& range, std::string_view text, bool typing, const TextClipboard* clip) {
    const TextPosition from = clamped(std::min(range.from, range.to)), to = clamped(std::max(range.from, range.to));
    std::string inserted = normalized(text);
    if (from == to && inserted.empty())
        return;
    Step step{.edits = {{from, this->text({from, to}), std::move(inserted), {}, {}}}, .anchorBefore = anchor_, .caretBefore = caret_, .typing = typing};
    auto& change = step.edits.front();
    if (clip && clip->text == change.inserted) {
        // Only the first line shares the insertion column. Gaps retain the destination's default style.
        const auto place = [&](TextPosition p) {
            if (p.line == clip->origin.line) p.column = from.column + (p.column - clip->origin.column);
            p.line = from.line + (p.line - clip->origin.line);
            return p;
        };
        change.insertedStyles.reserve(clip->blocks.size());
        for (const auto& block : clip->blocks)
            change.insertedStyles.push_back({{place(block.range.from), place(block.range.to)}, block.style});
    } else if (!blocks_.empty() && !change.inserted.empty()) {
        const auto format = blockStyleAt(from);
        if (format != TextBlockStyle{}) {
            change.insertedStyles.push_back({{from, endOf(from, change.inserted)}, format});
            step.typing = false;
        }
    }
    const TextPosition end = apply(step.edits.front());
    caret_ = anchor_ = end;
    column_.reset();
    step.anchorAfter = step.caretAfter = end;
    if (typing && !step.edits.front().removedStyles.empty()) step.typing = false;
    record(std::move(step));
    scrollTo(caret_);
    restartBlink();
    notifyCaret();
    if (onChanged_)
        onChanged_();
}

TextPosition TextEdit::replace(const TextRange& range, std::string_view text) {
    edit(range, text, false);
    return caret_;
}

void TextEdit::append(std::string_view text, LineTone tone) {
    const AppendLine line{text, tone};
    appendLines({&line, 1});
}

void TextEdit::appendLines(std::span<const AppendLine> lines) {
    if (lines.empty()) return;
    const bool atEnd = offsetY_ >= maximumOffsetY() - 0.5;
    const bool empty = !appendedEmptyLine_ && lines_.size() == 1 && lines_.back().empty();
    const TextPosition end{lines_.size() - 1, lines_.back().size()};
    // Scan from the newest line so even one message with many breaks costs only
    // as many rows as we keep. Views are consumed before apply changes the text.
    std::vector<AppendLine> rows;
    rows.reserve(maximumLines_ ? std::min(lines.size(), maximumLines_) : lines.size());
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        auto text = it->text;
        for (;;) {
            auto pos = text.find_last_of("\r\n");
            rows.push_back({pos == text.npos ? text : text.substr(pos + 1), it->tone});
            if (pos == text.npos || rows.size() == maximumLines_) break;
            if (text[pos] == '\n' && pos && text[pos - 1] == '\r') --pos;
            text = text.substr(0, pos);
        }
        if (rows.size() == maximumLines_) break;
    }
    if (undoEnabled_) {
        Edit edit{end, {}, {}, {}, {}};
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            if (!empty || it != rows.rbegin()) edit.inserted += '\n';
            edit.inserted += it->text;
        }
        apply(edit);
        for (std::size_t i = 0; i < rows.size(); ++i) tones_[tones_.size() - 1 - i] = rows[i].tone;
        Step step{.edits = {}, .anchorBefore = anchor_, .caretBefore = caret_, .anchorAfter = anchor_, .caretAfter = caret_};
        step.edits.push_back(std::move(edit));
        record(std::move(step));
    } else {
        // A rolling log can have millions of lines. Append directly, without
        // copying the previous line or moving the retained rows on eviction.
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            if (empty && it == rows.rbegin()) {
                lines_.back() = it->text;
                tones_.back() = it->tone;
            } else {
                lines_.emplace_back(it->text);
                tones_.push_back(it->tone);
                ++textBytes_;
            }
            textBytes_ += it->text.size();
        }
        changed(end.line, static_cast<std::ptrdiff_t>(rows.size() - (empty ? 1 : 0)));
        trimText();
    }
    appendedEmptyLine_ = lines_.size() == 1 && lines_.back().empty();
    if (atEnd) setVerticalOffset(maximumOffsetY());
    if (onChanged_) onChanged_();
}

void TextEdit::typed(std::string_view text) {
    if (readOnly_)
        return;
    const bool typing = text.size() <= 4 && text.find('\n') == std::string_view::npos && text != " ";
    edit(selection(), text, typing && !hasSelection());
}

// ---- undo ----

void TextEdit::undo() {
    if (undo_.empty())
        return;
    Step step = std::move(undo_.back());
    undo_.pop_back();
    const bool formatting = step.edits.front().styleEnd.has_value();
    for (auto it = step.edits.rbegin(); it != step.edits.rend(); ++it) {
        Edit inverse{it->at, it->inserted, it->removed, it->removedStyles, {}, it->styleEnd};
        apply(inverse);
    }
    anchor_ = clamped(step.anchorBefore);
    caret_ = clamped(step.caretBefore);
    if (!trimText()) redo_.push_back(std::move(step));
    notifyCaret();
    scrollTo(caret_);
    if (formatting && onFormattingChanged_) onFormattingChanged_();
    if (!formatting && onChanged_)
        onChanged_();
}

void TextEdit::redo() {
    if (redo_.empty())
        return;
    Step step = std::move(redo_.back());
    redo_.pop_back();
    const bool formatting = step.edits.front().styleEnd.has_value();
    for (Edit& e : step.edits)
        apply(e);
    anchor_ = clamped(step.anchorAfter);
    caret_ = clamped(step.caretAfter);
    if (!trimText()) undo_.push_back(std::move(step));
    notifyCaret();
    scrollTo(caret_);
    if (formatting && onFormattingChanged_) onFormattingChanged_();
    if (!formatting && onChanged_)
        onChanged_();
}

// ---- the caret and the selection ----

TextRange TextEdit::selection() const {
    return {std::min(anchor_, caret_), std::max(anchor_, caret_)};
}

TextPosition TextEdit::clamped(TextPosition p) const {
    p.line = std::min(p.line, lines_.size() - 1);
    p.column = std::min(p.column, lines_[p.line].size());
    return p;
}

void TextEdit::select(TextPosition anchor, TextPosition caret) {
    anchor_ = clamped(anchor);
    caret_ = clamped(caret);
    notifyCaret();
    column_.reset();
    scrollTo(caret_);
    restartBlink();
    invalidatePaint();
}

void TextEdit::selectAll() {
    anchor_ = {};
    caret_ = {lines_.size() - 1, lines_.back().size()};
    notifyCaret();
    invalidatePaint();
}

void TextEdit::copy() {
    UiHost* host = root() ? root()->host() : nullptr;
    if (!host || !hasSelection()) return;
    const auto range = selection();
    auto it = std::lower_bound(blocks_.begin(), blocks_.end(), range.from,
        [](const Block& b, TextPosition p) { return b.range.to <= p; });
    if (it == blocks_.end() || it->range.from >= range.to) {
        host->setClipboardText(text(range));
        return;
    }
    auto clip = std::make_shared<TextClipboard>();
    clip->text = text(range);
    clip->fonts = &root()->context().fonts;
    clip->origin = range.from;
    for (; it != blocks_.end() && it->range.from < range.to; ++it) {
        auto style = it->style;
        if (style.font && &style.font->library() != clip->fonts) style.font = nullptr;
        clip->blocks.push_back({{std::max(range.from, it->range.from), std::min(range.to, it->range.to)}, style});
    }
    host->setClipboardText(clip->text);
    host->setClipboardStyles(std::move(clip));
}

void TextEdit::cut() {
    copy();
    if (!readOnly_ && hasSelection())
        edit(selection(), "", false);
}

void TextEdit::paste() {
    UiHost* host = root() ? root()->host() : nullptr;
    if (!host || readOnly_) return;
    const auto value = host->clipboardText();
    if (value.empty()) return;
    const auto clip = host->clipboardStyles();
    edit(selection(), value, false, clip && clip->fonts == &root()->context().fonts ? clip.get() : nullptr);
}

void TextEdit::moveTo(TextPosition p, bool extend, bool keepColumn) {
    caret_ = clamped(p);
    if (!extend)
        anchor_ = caret_;
    notifyCaret();
    if (!keepColumn)
        column_.reset();
    scrollTo(caret_);
    restartBlink();
    updateInputArea();
    invalidatePaint();
}

TextPosition TextEdit::nextPosition(TextPosition p, bool byWord) {
    const std::string& line = lines_[p.line];
    if (p.column >= line.size())
        return p.line + 1 < lines_.size() ? TextPosition{p.line + 1, 0} : p;
    if (byWord) {
        // over the spaces, then over a word (or over the other characters)
        std::size_t c = p.column;
        while (c < line.size() && space(line[c]))
            ++c;
        if (c < line.size() && wordChar(line[c])) {
            while (c < line.size() && wordChar(line[c]))
                ++c;
        } else {
            while (c < line.size() && !wordChar(line[c]) && !space(line[c]))
                ++c;
        }
        return {p.line, c};
    }
    return {p.line, laid(p.line).layout->nextOffset(p.column)};
}

TextPosition TextEdit::previousPosition(TextPosition p, bool byWord) {
    if (p.column == 0)
        return p.line > 0 ? TextPosition{p.line - 1, lines_[p.line - 1].size()} : p;
    const std::string& line = lines_[p.line];
    if (byWord) {
        std::size_t c = p.column;
        while (c > 0 && space(line[c - 1]))
            --c;
        if (c > 0 && wordChar(line[c - 1])) {
            while (c > 0 && wordChar(line[c - 1]))
                --c;
        } else {
            while (c > 0 && !wordChar(line[c - 1]) && !space(line[c - 1]))
                --c;
        }
        return {p.line, c};
    }
    return {p.line, laid(p.line).layout->previousOffset(p.column)};
}

TextPosition TextEdit::vertical(TextPosition p, std::ptrdiff_t lines) {
    if (wrap_) {
        const auto at = laid(p.line).layout->caret(p.column);
        if (!column_) column_ = at.top.x;
        auto line = p.line;
        auto row = static_cast<std::ptrdiff_t>(at.line) + lines;
        while (row < 0) {
            if (!line) return {};
            row += static_cast<std::ptrdiff_t>(laid(--line).layout->lines().size());
        }
        for (;;) {
            const auto& layout = *laid(line).layout;
            const auto rows = layout.lines();
            if (static_cast<std::size_t>(row) < rows.size()) {
                const auto& visual = rows[static_cast<std::size_t>(row)];
                auto col = layout.hitTest({*column_, visual.top + visual.height / 2});
                if (col == visual.end && col < lines_[line].size() && col > visual.begin)
                    col = layout.previousOffset(col);
                return {line, col};
            }
            if (++line >= lines_.size()) return {lines_.size() - 1, lines_.back().size()};
            row -= static_cast<std::ptrdiff_t>(rows.size());
        }
    }
    if (!column_)
        column_ = laid(p.line).layout->caret(p.column).top.x;
    const std::ptrdiff_t target = std::clamp<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(p.line) + lines, 0, static_cast<std::ptrdiff_t>(lines_.size()) - 1);
    if (lines < 0 && p.line == 0)
        return {0, 0};
    if (lines > 0 && p.line + 1 == lines_.size())
        return {p.line, lines_[p.line].size()};
    const std::size_t line = static_cast<std::size_t>(target);
    return {line, laid(line).layout->hitTest({*column_, lineHeight_ / 2})};
}

TextPosition TextEdit::home(TextPosition p) const {
    // the first character that is not a space, then the line's start
    const std::size_t first = leadingSpaces(lines_[p.line]);
    return {p.line, p.column == first ? 0 : first};
}

TextRange TextEdit::wordAt(TextPosition p) const {
    const std::string& line = lines_[p.line];
    std::size_t from = p.column, to = p.column;
    const auto same = [&](char c) {
        if (from < line.size())
            return wordChar(line[from]) == wordChar(c) && space(line[from]) == space(c);
        return wordChar(c);
    };
    if (from >= line.size() && from > 0)
        --from, to = from;
    while (from > 0 && same(line[from - 1]))
        --from;
    while (to < line.size() && same(line[to]))
        ++to;
    return {{p.line, from}, {p.line, to}};
}

void TextEdit::indent(bool out) {
    if (readOnly_)
        return;
    const TextRange sel = selection();
    std::size_t last = sel.to.line;
    if (sel.to.column == 0 && last > sel.from.line)
        --last;                                 // a selection ending at a line's start leaves that line
    const std::size_t width = static_cast<std::size_t>(style().tabWidth);
    Step step{.anchorBefore = anchor_, .caretBefore = caret_};
    for (std::size_t l = sel.from.line; l <= last; ++l) {
        if (out) {
            const std::size_t n = std::min(leadingSpaces(lines_[l]), width);
            if (n > 0)
                step.edits.push_back({{l, 0}, lines_[l].substr(0, n), std::string(), {}, {}});
        } else {
            step.edits.push_back({{l, 0}, std::string(), std::string(width, ' '), {}, {}});
        }
    }
    if (step.edits.empty())
        return;
    for (Edit& e : step.edits)
        apply(e);
    anchor_ = {sel.from.line, 0};
    caret_ = {last, lines_[last].size()};
    notifyCaret();
    step.anchorAfter = anchor_;
    step.caretAfter = caret_;
    record(std::move(step));
    invalidatePaint();
    if (onChanged_)
        onChanged_();
}

// ---- how it shows ----

void TextEdit::setReadOnly(bool readOnly) {
    readOnly_ = readOnly;
    restartBlink();
    invalidatePaint();
}

void TextEdit::setLineNumbers(bool shown) {
    lineNumbers_ = shown;
    invalidateLayout();
}

void TextEdit::setCurrentLineHighlighted(bool highlighted) {
    if (highlighted == currentLine_)
        return;
    currentLine_ = highlighted;
    invalidatePaint();
}

void TextEdit::setFramed(bool framed) {
    if (framed == framed_)
        return;
    framed_ = framed;
    invalidateLayout();
    invalidatePaint();
}

void TextEdit::setHighlighter(std::unique_ptr<Highlighter> highlighter) {
    highlighter_ = std::move(highlighter);
    statesKnown_ = 0;
    states_.assign(lines_.size(), 0);
    cache_.clear();
    invalidatePaint();
}

void TextEdit::setFonts(std::vector<const text::Font*> fonts) {
    fonts_ = std::move(fonts);
    onStyleChanged();
}

std::vector<const text::Font*> TextEdit::fonts() const {
    std::vector<const text::Font*> result = fonts_;
    if (const UiContext* ui = context()) {
        const text::Font* fallback = &ui->defaultFont();
        if (std::find(result.begin(), result.end(), fallback) == result.end())
            result.push_back(fallback);
    }
    return result;
}

void TextEdit::measureLine() {
    if (!context())
        return;
    // a line's height and a digit's width, from the fonts
    const text::TextLayout sample("0", text::TextStyle{fonts(), style().fontSize, lineSpacing_});
    if (!sample.lines().empty()) {
        lineHeight_ = std::ceil(sample.lines()[0].height);
        baseline_ = sample.lines()[0].baseline;
    }
    digitWidth_ = sample.size().width;
}

void TextEdit::highlightTo(std::size_t line) {
    if (states_.size() != lines_.size())
        states_.resize(lines_.size(), 0);
    if (statesKnown_ == 0) {
        states_[0] = 0;
        statesKnown_ = 1;
    }
    std::vector<TokenSpan> scratch;
    for (std::size_t l = statesKnown_; l <= line && l < lines_.size(); ++l) {
        scratch.clear();
        states_[l] = highlighter_->highlight(lines_[l - 1], states_[l - 1], scratch);
        statesKnown_ = l + 1;
    }
}

void TextEdit::setTextAlignment(text::TextAlignment alignment) {
    if (alignment_ == alignment) return;
    alignment_ = alignment;
    column_.reset();
    cache_.clear();
    invalidateLayout();
    invalidatePaint();
}

void TextEdit::setVerticalTextAlignment(text::VerticalAlignment alignment) {
    if (vertical_ == alignment) return;
    vertical_ = alignment;
    invalidatePaint();
    updateInputArea();
}

float TextEdit::documentTop() const {
    if (vertical_ == text::VerticalAlignment::Top) return text_.y;
    const float extra = text_.height - static_cast<float>(lineTop(lines_.size()));
    return text_.y + text::alignmentOffset(vertical_, std::max(0.f, extra));
}

void TextEdit::setTextDirection(std::optional<text::TextDirection> direction) {
    if (direction_ == direction) return;
    direction_ = direction;
    column_.reset();
    onStyleChanged();
    invalidatePaint();
}

void TextEdit::setLetterSpacing(float spacing) {
    if (!std::isfinite(spacing) || spacing == letterSpacing_) return;
    letterSpacing_ = spacing;
    column_.reset();
    onStyleChanged();
    invalidatePaint();
}

void TextEdit::setLineSpacing(float multiplier) {
    if (!std::isfinite(multiplier) || multiplier <= 0 || multiplier == lineSpacing_) return;
    // Keep the same paragraph at the top even when it contains several font sizes.
    const auto first = lineAt(offsetY_);
    const double height = lineTop(first + 1) - lineTop(first);
    const double fraction = height > 0 ? (offsetY_ - lineTop(first)) / height : 0;
    lineSpacing_ = multiplier;
    measureLine();
    cache_.clear();
    tops_.clear();
    reflow();
    smoothY_.stop();
    offsetY_ = lineTop(first) + fraction * (lineTop(first + 1) - lineTop(first));
    invalidateLayout();
    invalidatePaint();
}

void TextEdit::setWrap(bool wrap) {
    if (wrap == wrap_) return;
    wrap_ = wrap;
    offsetX_ = 0;
    onStyleChanged();
}

std::unique_ptr<text::TextLayout> TextEdit::makeLayout(std::size_t line) const {
    text::TextOptions options;
    options.direction = direction_.value_or(text::TextDirection::LeftToRight);
    options.alignment = alignment_;
    options.includeTrailingSpaces = !wrap_;
    options.alignmentWidth = alignmentWidth_;
    if (wrap_ && wrapWidth_ > 0) options.maxWidth = wrapWidth_;
    std::vector<text::FontSpan> spans;
    auto it = std::lower_bound(blocks_.begin(), blocks_.end(), TextPosition{line, 0},
        [](const Block& b, TextPosition p) { return b.range.to <= p; });
    for (; it != blocks_.end() && it->range.from.line <= line; ++it) {
        const auto& range = it->range;
        const auto begin = range.from.line == line ? range.from.column : 0;
        const auto end = range.to.line == line ? range.to.column : lines_[line].size();
        if (begin >= end) continue;
        auto* font = it->style.font;
        if (!font && it->style.face && context()) {
            try { font = &context()->fonts.resolve(*it->style.face); }
            catch (const std::exception&) {} // Missing external face: inherit the editor font.
        }
        spans.push_back({begin, end, font, it->style.size});
    }
    const text::TextStyle styleForLine{fonts(), style().fontSize, lineSpacing_, letterSpacing_};
    return std::make_unique<text::TextLayout>(lines_[line], styleForLine, options, spans);
}

// Plain logs keep the constant-height path. Variable height documents keep
// cumulative heights, never a glyph cache for the entire document.
double TextEdit::lineTop(std::size_t line) const {
    return line < tops_.size() ? tops_[line] : static_cast<double>(line) * lineHeight_;
}

std::size_t TextEdit::lineAt(double y) const {
    if (y <= 0) return 0;
    if (tops_.empty()) return std::min(lines_.size() - 1, static_cast<std::size_t>(y / lineHeight_));
    return std::min(lines_.size() - 1, static_cast<std::size_t>(std::upper_bound(tops_.begin(), tops_.end(), y) - tops_.begin() - 1));
}

void TextEdit::reflow() {
    if ((!wrap_ && blocks_.empty()) || !context()) {
        tops_.clear();
        return;
    }
    if (tops_.empty()) tops_.push_back(0);
    while (tops_.size() <= lines_.size()) {
        const auto line = tops_.size() - 1;
        const auto layout = makeLayout(line);
        tops_.push_back(tops_.back() + std::max(lineHeight_, std::ceil(layout->size().height)));
        if (!wrap_) widest_ = std::max(widest_, layout->size().width);
    }
}

float TextEdit::caretHeight() {
    if (tops_.empty()) return lineHeight_;
    return laid(caret_.line).layout->caret(caret_.column).height;
}

const TextEdit::Laid& TextEdit::laid(std::size_t line) {
    if (const auto it = cache_.find(line); it != cache_.end())
        return it->second;
    Laid laid;
    laid.layout = makeLayout(line);
    widest_ = std::max(widest_, laid.layout->size().width);
    if (const LineTone tone = lineTone(line); tone != LineTone::Normal) {
        // a line of a log: all of it in its tone's color
        const TextEditStyle& s = style();
        const Color color = tone == LineTone::Muted     ? s.muted
                            : tone == LineTone::Success ? s.success
                            : tone == LineTone::Warning ? s.warning
                                                        : s.error;
        laid.colors.push_back({0, static_cast<std::uint32_t>(lines_[line].size()), color});
    } else if (highlighter_) {
        highlightTo(line);
        std::vector<TokenSpan> tokens;
        highlighter_->highlight(lines_[line], states_[line], tokens);
        const TextEditStyle& s = style();
        for (const TokenSpan& t : tokens) {
            Color color = s.text;
            switch (t.kind) {
            case TokenKind::Text: continue;
            case TokenKind::Keyword: color = s.keyword; break;
            case TokenKind::Type: color = s.type; break;
            case TokenKind::String: color = s.string; break;
            case TokenKind::Number: color = s.number; break;
            case TokenKind::Comment: color = s.comment; break;
            case TokenKind::Preprocessor: color = s.preprocessor; break;
            case TokenKind::Function: color = s.function; break;
            }
            laid.colors.push_back({t.begin, t.end, color});
        }
    }
    auto block = std::lower_bound(blocks_.begin(), blocks_.end(), TextPosition{line, 0},
        [](const Block& b, TextPosition p) { return b.range.to <= p; });
    for (; block != blocks_.end() && block->range.from.line <= line; ++block) {
        const auto& [range, format] = *block;
        const auto begin = static_cast<std::uint32_t>(range.from.line == line ? range.from.column : 0);
        const auto end = static_cast<std::uint32_t>(range.to.line == line ? range.to.column : lines_[line].size());
        if (begin >= end) continue;
        if (format.foreground) {
            // Preserve token or line colors outside this explicit override.
            auto& colors = laid.colors;
            if (colors.empty() || colors.back().end <= begin) colors.push_back({begin, end, *format.foreground});
            else {
                std::vector<text::ColorSpan> merged;
                for (const auto& c : colors)
                    if (c.begin < begin) merged.push_back({c.begin, std::min(c.end, begin), c.color});
                merged.push_back({begin, end, *format.foreground});
                for (const auto& c : colors)
                    if (c.end > end) merged.push_back({std::max(c.begin, end), c.end, c.color});
                colors = std::move(merged);
            }
        }
        if (!format.background && !format.underline && !format.strikeout) continue;
        for (auto rect : laid.layout->selectionRects(begin, end)) {
            if (format.background) laid.backgrounds.push_back({rect, *format.background});
            if (!format.underline && !format.strikeout) continue;
            const auto rows = laid.layout->lines();
            const auto row = std::lower_bound(rows.begin(), rows.end(), rect.y, [](auto& r, float y) { return r.top < y; });
            if (row == rows.end()) continue;
            const auto em = format.size > 0 ? format.size : style().fontSize;
            const auto color = format.foreground.value_or(style().text);
            rect.height = std::max(1.f, em / 16);
            if (format.underline) { rect.y = row->baseline + rect.height; laid.marks.push_back({rect, color}); }
            if (format.strikeout) { rect.y = row->baseline - em * .3f; laid.marks.push_back({rect, color}); }
        }
    }
    return cache_.emplace(line, std::move(laid)).first->second;
}

void TextEdit::trimCache() {
    // many laid out: those far from what shows go
    const auto [first, last] = shownLines();
    if (cache_.size() <= (last - first) + 2 * keptAround)
        return;
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (it->first + keptAround < first || it->first > last + keptAround)
            it = cache_.erase(it);
        else
            ++it;
    }
}

// ---- scrolling ----

float TextEdit::gutterWidth() const {
    if (!lineNumbers_)
        return 0;
    std::size_t digits = 1;
    for (std::size_t n = lines_.size(); n >= 10; n /= 10)
        ++digits;
    return static_cast<float>(std::max<std::size_t>(digits, 3)) * digitWidth_ + 2 * gutterPad;
}

double TextEdit::maximumOffsetY() const {
    return std::max(0.0, lineTop(lines_.size()) - text_.height);
}

float TextEdit::maximumOffsetX() const {
    if (wrap_ || widest_ <= text_.width - 2 * textPad) return 0;
    return std::max(0.0f, widest_ + textPad + 4 * digitWidth_ - text_.width);
}

void TextEdit::setScrollGroup(std::shared_ptr<ScrollGroup> group) {
    if (group == scrollGroup_) return;
    if (scrollGroup_) std::erase(scrollGroup_->editors_, this);
    scrollGroup_ = std::move(group);
    if (scrollGroup_) scrollGroup_->editors_.push_back(this);
}

void TextEdit::setVerticalOffset(double offset) {
    smoothY_.stop();
    showY(offset);
}

void TextEdit::setHorizontalOffset(float offset) {
    smoothX_.stop();
    showX(offset);
}

void TextEdit::scrollSmoothly(double vertical, float horizontal, bool aimed) {
    const UiContext* ui = context();
    const Duration duration = ui ? Duration(ui->theme.motion.scroll) : Duration::zero();
    // to the nearest line's top (or the end): the line at the top shows whole
    const double limit = maximumOffsetY();
    vertical = std::clamp(vertical, 0.0, limit);
    if (tops_.empty() && vertical < limit - 0.5 && lineHeight_ > 0)
        vertical = std::min(limit, std::round(vertical / lineHeight_) * lineHeight_);
    horizontal = std::clamp(horizontal, 0.0f, maximumOffsetX());
    if (vertical != smoothY_.target(offsetY_))
        smoothY_.scrollTo(scheduler(), offsetY_, vertical, duration, aimed);
    if (horizontal != static_cast<float>(smoothX_.target(offsetX_)))
        smoothX_.scrollTo(scheduler(), offsetX_, horizontal, duration);
}

void TextEdit::showY(double offset) {
    offset = std::clamp(offset, 0.0, maximumOffsetY());
    if (offset == offsetY_)
        return;
    offsetY_ = offset;
    if (scrollGroup_ && !scrollGroup_->syncing_) {
        scrollGroup_->syncing_ = true;
        for (auto* peer : scrollGroup_->editors_)
            if (peer != this) peer->setVerticalOffset(offset);
        scrollGroup_->syncing_ = false;
    }
    updateInputArea();
    invalidatePaint();
}

void TextEdit::showX(float offset) {
    offset = std::clamp(offset, 0.0f, maximumOffsetX());
    if (offset == offsetX_)
        return;
    offsetX_ = offset;
    invalidatePaint();
}

std::pair<std::size_t, std::size_t> TextEdit::shownLines() const {
    if (lineHeight_ <= 0 || text_.height <= 0)
        return {0, 0};
    if (!tops_.empty()) {
        const auto bottom = std::lower_bound(tops_.begin(), tops_.end(), offsetY_ + text_.height);
        return {lineAt(offsetY_), std::min(lines_.size(), static_cast<std::size_t>(bottom - tops_.begin()))};
    }
    const std::size_t first = std::min(static_cast<std::size_t>(offsetY_ / lineHeight_), lines_.size());
    const std::size_t last = std::min(static_cast<std::size_t>(std::ceil((offsetY_ + text_.height) / lineHeight_)), lines_.size());
    return {first, last};
}

std::size_t TextEdit::pageLines() const {
    return static_cast<std::size_t>(std::max(1.f, text_.height / lineHeight_ - 1));
}

void TextEdit::scrollTo(TextPosition position) {
    if (text_.height <= 0)
        return;
    position = clamped(position);
    const auto caret = laid(position.line).layout->caret(position.column);
    const double top = lineTop(position.line) + caret.top.y;
    const float height = tops_.empty() ? lineHeight_ : caret.height;
    if (top < offsetY_)
        setVerticalOffset(top);
    else if (top + height > offsetY_ + text_.height)
        setVerticalOffset(top + height - text_.height);
    if (wrap_) return;
    // across, with a few characters' room past the caret
    const float x = caret.top.x;
    const float room = 4 * digitWidth_;
    if (x < offsetX_ + room)
        setHorizontalOffset(x - room);
    else if (x + room > offsetX_ + text_.width - textPad)
        setHorizontalOffset(x + room - text_.width + textPad);
}

Point TextEdit::pointOf(TextPosition position) {
    position = clamped(position);
    const auto pos = laid(position.line).layout->caret(position.column).top;
    return {text_.x + textPad - offsetX_ + pos.x, documentTop() + static_cast<float>(lineTop(position.line) - offsetY_) + pos.y};
}

TextPosition TextEdit::positionAt(Point point) {
    const double y = point.y - documentTop() + offsetY_;
    const std::size_t line = lineAt(y);
    const float x = point.x - (text_.x + textPad) + offsetX_;
    return {line, laid(line).layout->hitTest({x, static_cast<float>(y - lineTop(line))})};
}

// ---- layout ----

Size TextEdit::measureContent(Size available) {
    return {std::isfinite(available.width) ? available.width : 480.0f, std::isfinite(available.height) ? available.height : 320.0f};
}

void TextEdit::arrangeContent(const Rect& content) {
    area_ = content;
    if (framed_) {
        // inside its border, a little room around the text
        const float border = context() ? context()->theme.lineEdit.borderWidth : 1.0f;
        const float x = 4 + border, y = 3 + border;
        area_ = {content.x + x, content.y + y, std::max(0.0f, content.width - 2 * x), std::max(0.0f, content.height - 2 * y)};
    }
    const Rect inner = area_;
    const float gutter = gutterWidth();
    const float barWidth = context() ? context()->theme.scrollBar.width : 8.0f;
    text_ = {inner.x + gutter, inner.y, std::max(0.0f, inner.width - gutter), inner.height};
    const auto fit = [&] {
        const float width = wrap_ ? std::max(1.f, text_.width - 2 * textPad) : 0;
        if (width == wrapWidth_) return;
        wrapWidth_ = width;
        tops_.clear();
        cache_.clear();
        widest_ = 0;
        reflow();
    };
    // On an unchanged viewport, keep the last width instead of laying out
    // the whole document twice on each keystroke.
    const auto narrow = std::max(0.0f, text_.width - barWidth);
    const bool sameBar = wrap_ && showBar_ && wrapWidth_ == std::max(1.f, narrow - 2 * textPad) &&
                         lineTop(lines_.size()) > inner.height + .5;
    if (!sameBar) fit();
    showBar_ = lineTop(lines_.size()) > inner.height + 0.5;
    if (showBar_)
        text_.width = narrow;
    // Unwrapped rows are positioned in the viewport without reflowing the document.
    const bool left = alignment_ == text::TextAlignment::Left || (alignment_ == text::TextAlignment::Start &&
        direction_.value_or(text::TextDirection::LeftToRight) == text::TextDirection::LeftToRight);
    const float box = wrap_ || left ? 0.f : std::max(0.f, text_.width - 2 * textPad);
    if (alignmentWidth_ != box) {
        alignmentWidth_ = box;
        cache_.clear();
        column_.reset();
    }
    fit();
    // a bar across under the lines when one laid out so far is longer than shows
    showAcross_ = maximumOffsetX() > 0;
    if (showAcross_)
        text_.height = std::max(0.0f, text_.height - barWidth);
    offsetY_ = std::clamp(offsetY_, 0.0, maximumOffsetY());
    offsetX_ = std::clamp(offsetX_, 0.0f, maximumOffsetX());
    if (hasFocus()) updateInputArea();
}

// ---- painting ----

void TextEdit::paint(PaintContext& context) {
    const TextEditStyle& s = style();
    paint::Painter& p = context.painter;
    if (framed_) {
        const LineEditStyle& f = context.ui.theme.lineEdit;
        const VisualState state{.hovered = hovered(), .focused = hasFocus(), .disabled = !enabledInTree()};
        const Rect r{0, 0, size().width, size().height};
        frameBorder_.to(scheduler(), f.borderWidth > 0 ? f.border.resolve(state) : Color{0, 0, 0, 0}, context.ui.theme.motion.fast);
        frameGlow_.to(scheduler(), state.focused ? f.focusRing : withAlpha(f.focusRing, 0), context.ui.theme.motion.normal);
        // A multiline frame keeps its corners clear of the text and scroll bars.
        const float radius = std::min(f.cornerRadius, 6.0f);
        paintFocusGlow(p, r, radius, frameGlow_.value());
        paintSunken(p, r, radius, f.background.resolve(state), frameBorder_.value(), f.bevel);
        if (state.focused && f.focusLineWidth > 0) {
            // along the bottom, within the rounded corners
            p.pushClip(r);
            p.fillRoundedRect({r.x, r.bottom() - f.focusLineWidth - radius, r.width, f.focusLineWidth + radius},
                              radius, f.focusLine);
            p.fillRect({r.x, r.bottom() - f.focusLineWidth - radius, r.width, radius}, f.background.resolve(state));
            p.popClip();
        }
    } else {
        p.fillRect(area_, s.background);
    }
    if (lineNumbers_)
        p.fillRect({area_.x, area_.y, text_.x - area_.x, area_.height}, s.gutter);
    trimCache();
    const auto [first, last] = shownLines();
    const TextRange sel = selection();
    const bool focused = hasFocus();
    const std::vector<const text::Font*> numberFonts = fonts();
    const float documentY = documentTop();

    p.pushClip(text_);
    for (std::size_t line = first; line < last; ++line) {
        const float y = documentY + static_cast<float>(lineTop(line) - offsetY_);
        const Laid& l = laid(line);
        const Point origin{text_.x + textPad - offsetX_, y};
        if (currentLine_ && line == caret_.line && !hasSelection() && !readOnly_)
            p.fillRect({text_.x, y, text_.width, static_cast<float>(lineTop(line + 1) - lineTop(line))}, s.currentLine);
        for (const auto& [r, color] : l.backgrounds)
            p.fillRect({origin.x + r.x, y + r.y, r.width, r.height}, color);
        // the selection: its part of the line, and the line's end when it goes on past it
        if (!sel.empty() && line >= sel.from.line && line <= sel.to.line) {
            const std::size_t from = line == sel.from.line ? sel.from.column : 0;
            const std::size_t to = line == sel.to.line ? sel.to.column : lines_[line].size();
            for (const Rect& r : l.layout->selectionRects(from, to))
                p.fillRect({origin.x + r.x, y + r.y, r.width, tops_.empty() ? lineHeight_ : r.height}, s.selection);
            if (line < sel.to.line) {
                const auto end = l.layout->caret(lines_[line].size());
                const bool rtl = l.layout->lines()[end.line].rightToLeft;
                p.fillRect({origin.x + end.top.x - (rtl ? digitWidth_ / 2 : 0), y + end.top.y, digitWidth_ / 2, end.height}, s.selection);
            }
        }
        context.drawText(*l.layout, origin, s.text, l.colors);
        for (const auto& [r, color] : l.marks)
            p.fillRect({origin.x + r.x, y + r.y, r.width, r.height}, color);
    }
    // the caret: gliding to where it went (the theme's fast motion), in the text's coordinates (scrolling moves it with
    // the text)
    if (focused && !readOnly_) {
        const Point scrolled{text_.x + textPad - offsetX_, documentY - static_cast<float>(offsetY_)};
        const Point at = pointOf(caret_) - scrolled;
        if (!caretPlaced_) {
            caretPlaced_ = true;
            caretFrom_ = caretTo_ = at;
            caretGlide_.set(1);
        } else if (at != caretTo_) {
            caretFrom_ = caretFrom_ + (caretTo_ - caretFrom_) * caretGlide_.value();
            caretTo_ = at;
            caretGlide_.set(0);
            caretGlide_.animateTo(scheduler(), 1, context.ui.theme.motion.fast, Easing::OutCubic);
        }
        const bool gliding = caretGlide_.running();
        const Point shown = scrolled + caretFrom_ + (caretTo_ - caretFrom_) * caretGlide_.value();
        if ((caretShown_ || gliding) && caret_.line + 1 >= first && caret_.line <= last)
            p.fillRect({shown.x - 0.75f, shown.y, 1.5f, caretHeight()}, s.caret);
    } else {
        caretPlaced_ = false;       // focused again: where it is, at once
    }
    p.popClip();

    // the line numbers, at the end of the gutter
    if (lineNumbers_) {
        p.pushClip({area_.x, area_.y, text_.x - area_.x, area_.height});
        for (std::size_t line = first; line < last; ++line) {
            const float y = documentY + static_cast<float>(lineTop(line) - offsetY_);
            const text::TextLayout number(std::to_string(line + 1), text::TextStyle{numberFonts, s.fontSize, lineSpacing_});
            const float x = text_.x - gutterPad - number.size().width;
            context.drawText(number, {x, y}, line == caret_.line ? s.currentLineNumber : s.lineNumber);
        }
        p.popClip();
    }
}

void TextEdit::placeBars() {
    // (a code editor's lines run left to right in either direction: its bar at the right, as its gutter is at the left)
    const UiContext* ui = context();
    if (!ui) {
        bar_.hide();
        barAcross_.hide();
        return;
    }
    const ScrollBarStyle& s = ui->theme.scrollBar;
    if (showBar_)
        bar_.place({area_.right() - s.width, area_.y, s.width, showAcross_ ? area_.height - s.width : area_.height},
                   lineTop(lines_.size()), text_.height, offsetY_, smoothY_.target(offsetY_), false, s.minimumThumb);
    else
        bar_.hide();
    if (showAcross_)
        barAcross_.place({text_.x, text_.bottom(), text_.width, s.width}, widest_ + textPad + 4 * digitWidth_, text_.width, offsetX_,
                         smoothX_.target(offsetX_), false, s.minimumThumb);
    else
        barAcross_.hide();
}

void TextEdit::paintOver(PaintContext& context) {
    // a line laid out now that is longer than shows: a bar across from the next layout on
    if ((maximumOffsetX() > 0) != showAcross_)
        invalidateLayout();
    placeBars();
    bar_.paint(context, context.ui.theme.scrollBar);
    barAcross_.paint(context, context.ui.theme.scrollBar);
}

// ---- the caret's blink, the input method ----

void TextEdit::restartBlink() {
    caretShown_ = true;
    blinks_ = 0;
    Scheduler* s = scheduler();
    if (!s || !hasFocus() || readOnly_) {
        blink_.stop();
        return;
    }
    blink_.start(*s, std::chrono::milliseconds(530), [this] {
        caretShown_ = !caretShown_;
        invalidatePaint();
        if (++blinks_ >= 20 && caretShown_)
            blink_.stop();
    }, true);
}

void TextEdit::updateInputArea() {
    UiRoot* r = root();
    if (!r || !r->host() || !hasFocus() || readOnly_)
        return;
    const Point at = mapToRoot(pointOf(caret_));
    r->host()->setTextInputArea({at.x, at.y, 1, caretHeight()});
}

// ---- events ----

std::optional<platform::Cursor> TextEdit::cursorAt(Point point) const {
    // over its lines, and while they are selected by a drag; the arrow over its bars
    const bool overBar = bar_.track().contains(point) || barAcross_.track().contains(point);
    if (selecting_ || (!bar_.dragging() && !barAcross_.dragging() && !overBar && text_.contains(point)))
        return platform::Cursor::Text;
    return Widget::cursorAt(point);
}

void TextEdit::onHoverChanged(bool hovered) {
    if (framed_)
        invalidatePaint();          // its frame as hovered
    if (!hovered) {
        bar_.leave();
        barAcross_.leave();
    }
}

void TextEdit::showMenu(Point at) {
    const auto keys = [](platform::Key key) { return LocalizedText(Shortcut{key, platform::shortcutModifier}.text()); };
    const bool any = lines_.size() > 1 || !lines_.front().empty();
    std::vector<MenuItem> items;
    if (!readOnly_)
        items.push_back({.text = tr("Cut"), .onTriggered = [this] { cut(); }, .shortcut = keys(platform::Key::X), .enabled = hasSelection()});
    items.push_back({.text = tr("Copy"), .onTriggered = [this] { copy(); }, .shortcut = keys(platform::Key::C), .enabled = hasSelection()});
    if (!readOnly_)
        items.push_back({.text = tr("Paste"), .onTriggered = [this] { paste(); }, .shortcut = keys(platform::Key::V)});
    items.push_back(MenuItem::separatorItem());
    items.push_back({.text = tr("Select All"), .onTriggered = [this] { selectAll(); }, .shortcut = keys(platform::Key::A), .enabled = any});
    if (onContextMenu_)
        onContextMenu_(items);
    showContextMenu(*this, at, std::move(items));
}

void TextEdit::onMouse(MouseEvent& event) {
    switch (event.type) {
    case MouseEventType::Wheel: {
        // a step from where it is going (further as the wheel turns faster; down: snapped to lines); a touchpad's fractions
        // as they come
        const bool across = platform::hasAny(event.modifiers, platform::KeyModifiers::Shift) || event.wheelDelta.x != 0;
        const float by = event.wheelDelta.x != 0 ? event.wheelDelta.x : -event.wheelDelta.y;
        const UiContext* ui = context();
        const Duration duration = ui ? Duration(ui->theme.motion.scroll) : Duration::zero();
        WheelScroll w;
        if (across) {
            w = wheelScroll(smoothX_, scheduler(), offsetX_, by * wheelLines * 2 * digitWidth_, event.wheelPrecise, maximumOffsetX());
            if (w.moved)
                smoothX_.scrollTo(scheduler(), offsetX_, w.target, duration, w.aimed);
        } else {
            w = wheelScroll(smoothY_, scheduler(), offsetY_, -event.wheelDelta.y * wheelLines * lineHeight_, event.wheelPrecise, maximumOffsetY());
            if (w.moved && w.aimed)
                scrollSmoothly(w.target, static_cast<float>(smoothX_.target(offsetX_)), true);
            else if (w.moved)
                smoothY_.scrollTo(scheduler(), offsetY_, w.target, duration);
        }
        // what does not move this one may move what is around it
        event.handled = w.moved;
        break;
    }
    case MouseEventType::Press: {
        if (event.button == platform::MouseButton::Right) {
            event.handled = true;
            focus();
            showMenu(event.position);
            return;
        }
        if (event.button != platform::MouseButton::Left)
            return;
        event.handled = true;
        focus();
        placeBars();
        if (bar_.mouse(event) || barAcross_.mouse(event))       // a thumb pressed, or a track: a page
            return;
        const TextPosition at = positionAt(event.position);
        clicks_ = std::min(event.clicks, 3);
        if (clicks_ == 2) {
            const TextRange word = wordAt(at);
            anchor_ = word.from;
            moveTo(word.to, true);
        } else if (clicks_ == 3) {
            anchor_ = {at.line, 0};
            moveTo(at.line + 1 < lines_.size() ? TextPosition{at.line + 1, 0} : TextPosition{at.line, lines_[at.line].size()}, true);
        } else {
            moveTo(at, platform::hasAny(event.modifiers, platform::KeyModifiers::Shift));
        }
        selecting_ = true;
        break;
    }
    case MouseEventType::Move:
        placeBars();
        if (const bool down = bar_.mouse(event), across = barAcross_.mouse(event); down || across) {     // a thumb dragged
            event.handled = true;
        } else if (selecting_) {
            moveTo(positionAt(event.position), true);
            event.handled = true;
        }
        break;
    case MouseEventType::Release:
        if (event.button != platform::MouseButton::Left)
            return;
        selecting_ = false;
        bar_.mouse(event);
        barAcross_.mouse(event);
        invalidatePaint();
        event.handled = true;
        break;
    }
}

void TextEdit::onKey(KeyEvent& event) {
    if (!event.pressed)
        return;
    using platform::Key;
    const bool shift = platform::hasAny(event.modifiers, platform::KeyModifiers::Shift);
    const bool byWord = platform::hasAny(event.modifiers, platform::wordModifier);
    const bool shortcut = platform::hasAny(event.modifiers, platform::shortcutModifier);
    // A focused log must consume these keys before the window can undo a document edit.
    if (shortcut && !undoEnabled_ && hasFocus() && (event.key == Key::Z || event.key == Key::Y)) {
        event.handled = true;
        return;
    }
    const TextRange sel = selection();
    switch (event.key) {
    case Key::Left:
    case Key::Right: {
        const bool right = event.key == Key::Right;
        const auto& layout = *laid(caret_.line).layout;
        const auto row = layout.caret(caret_.column).line;
        const bool forward = right != layout.lines()[row].rightToLeft;
        if (hasSelection() && !shift) {
            const auto a = pointOf(sel.from), b = pointOf(sel.to);
            const bool to = a.y == b.y ? right == (b.x > a.x) : forward;
            moveTo(to ? sel.to : sel.from, false);
        } else if (byWord || !direction_) {
            moveTo(forward ? nextPosition(caret_, byWord) : previousPosition(caret_, byWord), shift);
        } else {
            const auto next = layout.visualNeighbour(caret_.column, right);
            if (next != caret_.column) {
                moveTo({caret_.line, next}, shift);
            } else if (forward) {
                if (row + 1 < layout.lines().size()) moveTo({caret_.line, layout.lines()[row + 1].begin}, shift);
                else if (caret_.line + 1 < lines_.size()) moveTo({caret_.line + 1, 0}, shift);
            } else if (row > 0) {
                moveTo({caret_.line, layout.previousOffset(layout.lines()[row].begin)}, shift);
            } else if (caret_.line > 0) {
                moveTo({caret_.line - 1, lines_[caret_.line - 1].size()}, shift);
            }
        }
        break;
    }
    case Key::Up: moveTo(vertical(caret_, -1), shift, true); break;
    case Key::Down: moveTo(vertical(caret_, 1), shift, true); break;
    case Key::PageUp: moveTo(vertical(caret_, -static_cast<std::ptrdiff_t>(pageLines())), shift, true); break;
    case Key::PageDown: moveTo(vertical(caret_, static_cast<std::ptrdiff_t>(pageLines())), shift, true); break;
    case Key::Home: moveTo(shortcut ? TextPosition{} : home(caret_), shift); break;
    case Key::End:
        moveTo(shortcut ? TextPosition{lines_.size() - 1, lines_.back().size()} : TextPosition{caret_.line, lines_[caret_.line].size()}, shift);
        break;
    case Key::Backspace:
        if (readOnly_)
            return;
        if (hasSelection()) {
            edit(sel, "", false);
        } else if (!byWord && caret_.column > 0 && leadingSpaces(lines_[caret_.line]) >= caret_.column) {
            // in the indent: back to the tab stop before
            const std::size_t width = static_cast<std::size_t>(style().tabWidth);
            const std::size_t to = (caret_.column - 1) / width * width;
            edit({{caret_.line, to}, caret_}, "", false);
        } else {
            edit({previousPosition(caret_, byWord), caret_}, "", false);
        }
        break;
    case Key::Delete:
        if (readOnly_)
            return;
        edit(hasSelection() ? sel : TextRange{caret_, nextPosition(caret_, byWord)}, "", false);
        break;
    case Key::Enter: {
        if (readOnly_)
            return;
        // the indent of the line, as far as the caret
        const std::string& line = lines_[sel.from.line];
        typed("\n" + line.substr(0, std::min(leadingSpaces(line), sel.from.column)));
        break;
    }
    case Key::Tab:
        if (readOnly_)
            return;
        if (shift || (hasSelection() && sel.from.line != sel.to.line)) {
            indent(shift);
        } else {
            const std::size_t width = static_cast<std::size_t>(style().tabWidth);
            typed(std::string(width - sel.from.column % width, ' '));
        }
        break;
    case Key::A:
        if (!shortcut)
            return;
        selectAll();
        break;
    case Key::C:
    case Key::X:
        if (!shortcut)
            return;
        if (event.key == Key::X)
            cut();
        else
            copy();
        break;
    case Key::V:
        if (!shortcut || readOnly_)
            return;
        paste();
        break;
    case Key::Z:
        if (!shortcut || readOnly_)
            return;
        if (shift)
            redo();
        else
            undo();
        break;
    case Key::Y:
        if (!shortcut || readOnly_)
            return;
        redo();
        break;
    default: return;
    }
    event.handled = true;
}

void TextEdit::onText(TextEvent& event) {
    // what an input method composes is typed when it is done
    if (event.composing || readOnly_)
        return;
    typed(event.text);
    event.handled = true;
}

void TextEdit::onFocusChanged(bool focused) {
    if (framed_)
        invalidatePaint();          // its frame's focus ring
    if (UiHost* host = root() ? root()->host() : nullptr) {
        if (focused && !readOnly_) {
            host->startTextInput();
            updateInputArea();
        } else if (!focused) {
            host->stopTextInput();
        }
    }
    restartBlink();
    invalidatePaint();
}

void TextEdit::onRootChanged() {
    onStyleChanged();
}

void TextEdit::onStyleChanged() {
    measureLine();
    cache_.clear();
    tops_.clear();
    widest_ = 0;
    reflow();
    invalidateLayout();
}

} // namespace glw
