// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// Text that is shown: one line, or wrapped to the width it gets. Start and End follow the layout direction; the text
// itself has its own direction (Persian is right to left in a left to right interface too). Its text is a LocalizedText:
// shown as it is, or translated (glw::tr) into the language in effect. Not under the mouse by default: a click on a label
// is one on what holds it.
#include <GLWidgets/Core/Color.hpp>
#include <GLWidgets/Export.hpp>
#include <GLWidgets/Text/TextLayout.hpp>
#include <GLWidgets/Widgets/Localization.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

#include <optional>
#include <string>

namespace glw {

class GLW_EXPORT Label : public Widget {
public:
    // What a label is made with (ui::Label): designated initializers, in this order.
    struct Props {
        LocalizedText text;
        float fontSize = 0;                             // dips; 0: the theme's
        std::optional<Color> color;                     // none: the theme's text color
        bool muted = false;                             // with no color: the theme's muted text color
        text::TextAlignment alignment = text::TextAlignment::Start;
        bool wrap = false;
        bool elide = false;                             // show … when width (or wrapped height) runs out
        std::size_t maxLines = 0;                       // zero allows all wrapped lines
    };

    explicit Label(Props props);
    explicit Label(LocalizedText text = {});

    void setText(LocalizedText text);
    const LocalizedText& text() const { return text_; }
    // What it shows: its text in the language in effect.
    std::string shownText() const { return translate(text_); }
    void setFontSize(float size);                       // dips; 0: the theme's
    void setColor(std::optional<Color> color);          // none: the theme's text color
    void setTextAlignment(text::TextAlignment alignment);
    text::TextAlignment textAlignment() const { return alignment_; }
    void setVerticalTextAlignment(text::VerticalAlignment alignment);
    text::VerticalAlignment verticalTextAlignment() const { return vertical_; }
    // Unset keeps Start/End relative to the UI. Auto follows each paragraph.
    void setTextDirection(std::optional<text::TextDirection> direction);
    void setLetterSpacing(float spacing);
    float letterSpacing() const { return letterSpacing_; }
    std::optional<text::TextDirection> textDirection() const { return direction_; }
    void setWrap(bool wrap);
    bool wrap() const { return wrap_; }
    void setMaxLines(std::size_t lines);
    std::size_t maxLines() const { return maxLines_; }
    // Multiplier of each visual line's natural height, including soft wraps.
    void setLineSpacing(float multiplier);
    float lineSpacing() const { return lineSpacing_; }
    void setElide(bool elide);
    bool elide() const { return elide_; }
    // Whether the last paint shortened the caption.
    bool elided() const { return elided_.has_value() && elidedWidth_ == content_.width; }

protected:
    std::optional<ToolTip> toolTipAt(Point point) const override {
        if (elided() && !toolTip()) return ToolTip{.text = text_};
        return Widget::toolTipAt(point);
    }
    Size measureContent(Size available) override;
    void arrangeContent(const Rect& content) override;
    void paint(PaintContext& context) override;
    void onRootChanged() override;
    void onStyleChanged() override;
    void onLanguageChanged() override;

private:
    // The text laid out for `width` (unbounded: not wrapped), made again when what it depends on changed.
    const text::TextLayout* textLayout(float width);
    text::TextOptions layoutOptions(float maxWidth) const;
    const text::TextLayout* elidedLayout(float width, std::size_t rows);
    void textChanged();

    LocalizedText text_;
    float fontSize_ = 0;
    std::optional<Color> color_;
    bool muted_ = false;
    text::TextAlignment alignment_ = text::TextAlignment::Start;
    std::optional<text::TextDirection> direction_;
    float letterSpacing_ = 0;
    text::VerticalAlignment vertical_ = text::VerticalAlignment::Center;
    bool wrap_ = false;
    float lineSpacing_ = 1;
    bool elide_ = false;
    std::size_t maxLines_ = 0;

    std::optional<text::TextLayout> layout_;
    std::optional<text::TextLayout> elided_;
    float elidedWidth_ = -1;
    std::size_t elidedRows_ = 0;
    float layoutWidth_ = -1;
    bool layoutRightToLeft_ = false;
    Rect content_;
};

} // namespace glw
