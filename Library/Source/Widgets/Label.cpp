// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Label.hpp>

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace glw {

Label::Label(Props props)
    : text_(std::move(props.text)),
      fontSize_(props.fontSize),
      color_(props.color),
      muted_(props.muted),
      alignment_(props.alignment),
      wrap_(props.wrap),
      elide_(props.elide),
      maxLines_(props.maxLines) {
    setHitTestVisible(false);
}

Label::Label(LocalizedText text) : Label(Props{.text = std::move(text)}) {}

void Label::setText(LocalizedText text) {
    if (text != text_) {
        text_ = std::move(text);
        textChanged();
    }
}

void Label::textChanged() {
    elided_.reset();
    layout_.reset();
    invalidateLayout();
}

void Label::setFontSize(float size) {
    if (size != fontSize_) {
        fontSize_ = size;
        layout_.reset();
        invalidateLayout();
    }
}

void Label::setColor(std::optional<Color> color) {
    if (color != color_) {
        color_ = color;
        invalidatePaint();
    }
}

void Label::setTextAlignment(text::TextAlignment alignment) {
    if (alignment != alignment_) {
        alignment_ = alignment;
        layout_.reset();
        invalidateLayout();
    }
}

void Label::setVerticalTextAlignment(text::VerticalAlignment alignment) {
    if (vertical_ == alignment) return;
    vertical_ = alignment;
    invalidatePaint();
}

void Label::setTextDirection(std::optional<text::TextDirection> direction) {
    if (direction_ == direction) return;
    direction_ = direction;
    textChanged();
}

void Label::setLetterSpacing(float spacing) {
    if (!std::isfinite(spacing) || spacing == letterSpacing_) return;
    letterSpacing_ = spacing;
    textChanged();
}

void Label::setLineSpacing(float multiplier) {
    if (!std::isfinite(multiplier) || multiplier <= 0 || multiplier == lineSpacing_) return;
    lineSpacing_ = multiplier;
    textChanged();
}

void Label::setWrap(bool wrap) {
    if (wrap != wrap_) {
        wrap_ = wrap;
        textChanged();
    }
}

void Label::setElide(bool elide) {
    if (elide != elide_) {
        elide_ = elide;
        elided_.reset();
        invalidateLayout();
    }
}

void Label::setMaxLines(std::size_t lines) {
    if (maxLines_ == lines) return;
    maxLines_ = lines;
    elided_.reset();
    invalidateLayout();
}

void Label::onRootChanged() {
    layout_.reset();
}

void Label::onStyleChanged() {
    layout_.reset();        // the theme's font size
}

void Label::onLanguageChanged() {
    layout_.reset();
}

text::TextOptions Label::layoutOptions(float maxWidth) const {
    text::TextOptions options;
    options.maxWidth = maxWidth;
    options.direction = direction_.value_or(text::TextDirection::Auto);
    options.alignment = alignment_;
    if (!direction_ && alignment_ == text::TextAlignment::Start)
        options.alignment = rightToLeft() ? text::TextAlignment::Right : text::TextAlignment::Left;
    else if (!direction_ && alignment_ == text::TextAlignment::End)
        options.alignment = rightToLeft() ? text::TextAlignment::Left : text::TextAlignment::Right;
    return options;
}

const text::TextLayout* Label::textLayout(float width) {
    const UiContext* ui = context();
    if (!ui)
        return nullptr;
    // wrapped in its width, and half a dip more: a width rounded to pixels may be a little less than the text measured
    const float maxWidth = wrap_ ? width + 0.5f : unbounded;
    const bool rtl = rightToLeft();
    if (!layout_ || maxWidth != layoutWidth_ || rtl != layoutRightToLeft_) {
        const auto options = layoutOptions(maxWidth);
        const float size = fontSize_ > 0 ? fontSize_ : ui->theme.fontSize;
        layout_.emplace(ui->translator.resolve(text_), text::TextStyle{{&ui->defaultFont()}, size, lineSpacing_, letterSpacing_}, options);
        layoutWidth_ = maxWidth;
        layoutRightToLeft_ = rtl;
        elided_.reset();
    }
    return &*layout_;
}

const text::TextLayout* Label::elidedLayout(float width, std::size_t rows) {
    if (elided_ && elidedWidth_ == width && elidedRows_ == rows)
        return &*elided_;
    const auto& full = *layout_;
    const auto& last = full.lines()[rows - 1];
    auto options = layoutOptions(layoutWidth_);
    if (rows == 1)
        options.direction = last.rightToLeft ? text::TextDirection::RightToLeft : text::TextDirection::LeftToRight;
    // Only search the last visible row, and never split a grapheme.
    const std::string& text = full.text();
    std::vector<std::size_t> ends;
    for (auto at = last.begin; at < last.end;) {
        at = full.nextOffset(at);
        ends.push_back(at);
    }
    auto laidOut = [&](std::size_t end) {
        std::string start = text.substr(0, end);
        while (start.size() > last.begin && start.back() == ' ')
            start.pop_back();
        return text::TextLayout(start + "\xE2\x80\xA6", full.style(), options);
    };
    std::size_t low = 0, high = ends.size();       // how many graphemes: `low` fit, `high` may not
    while (low < high) {
        const std::size_t middle = (low + high + 1) / 2;
        const auto candidate = laidOut(ends[middle - 1]);
        if (candidate.lines().size() <= rows && candidate.size().width <= width + .5f)
            low = middle;
        else
            high = middle - 1;
    }
    elided_.emplace(laidOut(low > 0 ? ends[low - 1] : last.begin));
    elidedWidth_ = width;
    elidedRows_ = rows;
    return &*elided_;
}

Size Label::measureContent(Size available) {
    const text::TextLayout* layout = textLayout(available.width);
    if (!layout)
        return {};
    const auto lines = layout->lines();
    if (wrap_ && maxLines_ && lines.size() > maxLines_) {
        const auto& last = lines[maxLines_ - 1];
        return {std::min(layout->size().width, available.width), last.top + last.height};
    }
    if (elide_ && !wrap_)
        return {std::min(lines.front().width, available.width), lines.front().height};
    return layout->size();
}

void Label::arrangeContent(const Rect& content) {
    content_ = content;
}

void Label::paint(PaintContext& context) {
    if (content_.empty())
        return;
    const text::TextLayout* layout = textLayout(content_.width);
    if (!layout)
        return;
    const auto lines = layout->lines();
    std::size_t rows = lines.size();
    if (wrap_ && (maxLines_ || elide_)) {
        if (maxLines_) rows = std::min(rows, maxLines_);
        const auto visible = std::partition_point(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(rows),
            [&](const auto& line) { return line.top + line.height <= content_.height + .5f; });
        rows = std::max<std::size_t>(1, static_cast<std::size_t>(visible - lines.begin()));
    }
    if (!wrap_ && elide_ && (lines.size() > 1 || layout->size().width > content_.width + .5f))
        layout = elidedLayout(content_.width, 1);
    else if (rows < lines.size())
        layout = elidedLayout(content_.width, rows);
    else
        elided_.reset();
    const Size size = layout->size();
    // a wrapped text is aligned in its width by the layout; one line is placed here
    float x = content_.x;
    if (!wrap_) {
        const bool rtl = direction_ ? layout->lines().front().rightToLeft : rightToLeft();
        x += text::alignmentOffset(alignment_, rtl, content_.width - size.width);
    }
    const float y = content_.y + text::alignmentOffset(vertical_, content_.height - size.height) + layout->opticalOffset();
    const Palette& palette = context.ui.theme.palette;
    const bool overflows = x < content_.x || x + size.width > content_.right() ||
                           y < content_.y || y + size.height > content_.bottom();
    if (overflows)
        context.painter.pushClip(content_);
    context.drawText(*layout, {x, y}, color_ ? *color_ : muted_ ? palette.mutedText : palette.text);
    if (overflows)
        context.painter.popClip();
}

} // namespace glw
