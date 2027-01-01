// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Widget.hpp>

#include <GLWidgets/Core/Assert.hpp>
#include <GLWidgets/Text/DrawText.hpp>
#include <GLWidgets/Text/Font.hpp>
#include <GLWidgets/Core/Error.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

namespace glw {

void PaintContext::drawText(const text::TextLayout& layout, Point origin, Color color) const {
    text::drawText(painter, ui.atlas, layout, origin, color);
}

void PaintContext::drawText(const text::TextLayout& layout, Point origin, Color color, std::span<const text::ColorSpan> spans) const {
    text::drawText(painter, ui.atlas, layout, origin, color, spans);
}

struct Widget::ThemeOverride {
    std::shared_ptr<const Theme> theme;
    std::optional<UiContext> local;
    text::FontSpec font;
    std::optional<Color> textColor;

    void apply(Theme& inherited) const {
        if (theme) inherited = *theme;
        const float fontSize = font.size;
        if (fontSize > 0) {
            const float extra = std::max(0.0f, fontSize - inherited.fontSize) * 1.6f;
            inherited.itemView.rowHeight += extra;
            inherited.table.rowHeight += extra;
            inherited.fontSize = inherited.textEdit.fontSize = fontSize;
            inherited.chart.titleSize = fontSize + std::max(0.0f, inherited.chart.titleSize - inherited.chart.fontSize);
            inherited.chart.fontSize = fontSize;
        }
        if (textColor) {
            const auto ink = *textColor;
            inherited.palette.text = inherited.textEdit.text = inherited.lineEdit.text = ink;
            inherited.chart.text = inherited.chart.title = inherited.menuBar.text = inherited.menu.text = ink;
            inherited.itemView.headerText = inherited.table.headerText = ink;
            inherited.button.text = {ink, ink, ink, ink, inherited.button.text.disabled};
        }
    }
};

float Widget::fontSizeOverride() const { return themeOverride_ ? themeOverride_->font.size : 0; }
std::optional<Color> Widget::textColorOverride() const { return themeOverride_ ? themeOverride_->textColor : std::nullopt; }

const text::Font& UiContext::defaultFont() const { return fontOverride ? *fontOverride : fonts.defaultFont(); }

text::FontSpec Widget::fontOverride() const { return themeOverride_ ? themeOverride_->font : text::FontSpec{}; }

void Widget::setFontOverride(const text::FontSpec& font) {
    if (std::isfinite(font.size) && font.size >= 0 && font.face >= 0)
        updateOverrides(themeOverride_ ? themeOverride_->theme : nullptr, font, textColorOverride());
}

void Widget::setFontSizeOverride(float size) {
    auto font = fontOverride();
    font.size = size;
    setFontOverride(font);
}

void Widget::setTextColorOverride(std::optional<Color> color) {
    updateOverrides(themeOverride_ ? themeOverride_->theme : nullptr, fontOverride(), color);
}

void Widget::setThemeOverride(std::shared_ptr<const Theme> theme) {
    updateOverrides(std::move(theme), fontOverride(), textColorOverride());
}

void Widget::updateOverrides(std::shared_ptr<const Theme> theme, const text::FontSpec& font, std::optional<Color> textColor) {
    if (font == fontOverride() && textColor == textColorOverride() &&
        theme == (themeOverride_ ? themeOverride_->theme : nullptr)) return;
    auto previous = std::move(themeOverride_);
    if (theme || font != text::FontSpec{} || textColor) {
        themeOverride_ = std::make_unique<ThemeOverride>();
        themeOverride_->theme = std::move(theme);
        themeOverride_->font = font;
        themeOverride_->textColor = textColor;
    }
    if (root()) {
        updateContext(false);
        invalidateLayout();
        invalidatePaint();
    }
}

Widget::Widget() = default;
Widget::~Widget() = default;

// ---- the tree ----

Widget& Widget::addChild(std::unique_ptr<Widget> child, std::size_t index) {
    GLW_EXPECTS(child && !child->parent_ && !child->uiRoot_);
    Widget& added = *child;
    child->parent_ = this;
    index = std::min(index, children_.size());
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), std::move(child));
    if (root())
        added.notifyRootChanged();
    invalidateLayout();
    return added;
}

std::unique_ptr<Widget> Widget::removeChild(Widget& child) {
    GLW_EXPECTS(child.parent_ == this);
    const auto it = std::find_if(children_.begin(), children_.end(), [&](const auto& c) { return c.get() == &child; });
    UiRoot* shownBy = root();
    if (shownBy)
        shownBy->forget(child);     // while its ancestors are still known
    std::unique_ptr<Widget> removed = std::move(*it);
    children_.erase(it);
    removed->parent_ = nullptr;
    if (shownBy)
        removed->notifyRootChanged();
    invalidateLayout();
    return removed;
}

void Widget::setChildIndex(Widget& child, std::size_t index) {
    GLW_EXPECTS(child.parent_ == this);
    const auto it = std::find_if(children_.begin(), children_.end(), [&](const auto& c) { return c.get() == &child; });
    std::unique_ptr<Widget> moved = std::move(*it);
    children_.erase(it);
    index = std::min(index, children_.size());
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
    invalidateLayout();
}

UiRoot* Widget::root() const {
    const Widget* top = this;
    while (top->parent_)
        top = top->parent_;
    return top->uiRoot_;
}

void Widget::setRootOfTree(UiRoot* root) {
    uiRoot_ = root;
    notifyRootChanged();
}

void Widget::notifyRootChanged() {
    updateContext(true);
}

void Widget::updateContext(bool rootChanged) {
    ui_ = parent_ ? parent_->ui_ : uiRoot_ ? &uiRoot_->context() : nullptr;
    if (themeOverride_) {
        auto& local = themeOverride_->local;
        if (ui_) {
            local.emplace(*ui_);
            themeOverride_->apply(local->theme);
            const auto& spec = themeOverride_->font;
            if (spec.bold || spec.italic || spec.underline || spec.strikeout || spec.data || !spec.file.empty()) {
                try { local->fontOverride = &local->fonts.resolve(spec); }
                catch (const Error&) { local->fontOverride = &local->fonts.defaultFont(); }
            }
            ui_ = &*local;
        } else local.reset();
    }
    measureDirty_ = arrangeDirty_ = true;
    if (rootChanged) onRootChanged();
    else onStyleChanged();
    for (const auto& child : children_)
        child->updateContext(rootChanged);
}

// ---- geometry ----

paint::Transform Widget::transformToRoot() const {
    paint::Transform result;
    for (const Widget* w = this; w; w = w->parent_) {
        result = paint::Transform{1, {w->bounds_.x, w->bounds_.y}} * result;     // into its parent's children's coordinates
        if (w->parent_)
            result = w->parent_->childrenTransform() * result;                   // ... and the parent's own
    }
    return result;
}

Point Widget::mapToRoot(Point local) const {
    return transformToRoot().map(local);
}

Point Widget::mapFromRoot(Point point) const {
    return transformToRoot().unmap(point);
}

Rect Widget::contentRect() const {
    return padding_.deflate({0, 0, bounds_.width, bounds_.height}, rightToLeft());
}

void Widget::setToolTip(ToolTip tip) {
    if (tip.empty())
        toolTip_.reset();
    else
        toolTip_ = std::make_unique<ToolTip>(std::move(tip));
}

Scheduler* Widget::scheduler() const {
    const UiContext* ui = context();
    return ui ? ui->scheduler : nullptr;
}

const UiContext* Widget::context() const {
    return ui_;
}

std::string Widget::translate(const LocalizedText& text) const {
    if (const UiContext* ui = context())
        return ui->translator.resolve(text);
    return Translator().resolve(text);      // the source text, with its arguments
}

// ---- layout ----

void Widget::setLayout(std::unique_ptr<Layout> layout) {
    layout_ = std::move(layout);
    invalidateLayout();
}

void Widget::setMargin(Insets margin) {
    if (margin != margin_) {
        margin_ = margin;
        invalidateLayout();
    }
}

void Widget::setPadding(Insets padding) {
    if (padding != padding_) {
        padding_ = padding;
        invalidateLayout();
    }
}

void Widget::setSizePolicy(SizePolicy horizontal, SizePolicy vertical) {
    if (horizontalPolicy_ == horizontal && verticalPolicy_ == vertical) return;
    horizontalPolicy_ = horizontal;
    verticalPolicy_ = vertical;
    invalidateLayout();
}

Size Widget::minimumLayoutSize() const {
    auto minimum = leastSize();
    const auto hint = sizeHint();
    const auto lower = [](float value, float wanted, SizePolicy policy) {
        return policy == SizePolicy::Fixed || policy == SizePolicy::Minimum || policy == SizePolicy::MinimumExpanding ?
            std::max(value, wanted) : value;
    };
    return {lower(minimum.width, hint.width, horizontalSizePolicy()), lower(minimum.height, hint.height, verticalSizePolicy())};
}

Size Widget::maximumLayoutSize(Size available) const {
    auto maximum = greatestSize(available);
    const auto minimum = minimumLayoutSize();
    const auto hint = sizeHint();
    const auto upper = [](float value, float wanted, float least, SizePolicy policy) {
        return std::max(least, policy == SizePolicy::Fixed || policy == SizePolicy::Maximum ? std::min(value, wanted) : value);
    };
    return {upper(maximum.width, hint.width, minimum.width, horizontalSizePolicy()),
        upper(maximum.height, hint.height, minimum.height, verticalSizePolicy())};
}

void Widget::setFixedWidth(float width) {
    width = std::max(0.0f, width);
    setMinimumSize({width, minimumSize_.height});
    setMaximumSize({width, maximumSize_.height});
    setSizePolicy(SizePolicy::Fixed, verticalPolicy_);
}

void Widget::setFixedHeight(float height) {
    height = std::max(0.0f, height);
    setMinimumSize({minimumSize_.width, height});
    setMaximumSize({maximumSize_.width, height});
    setSizePolicy(horizontalPolicy_, SizePolicy::Fixed);
}

void Widget::setMinimumSize(Size size) {
    if (size != minimumSize_) {
        minimumSize_ = size;
        invalidateLayout();
    }
}

void Widget::setMaximumSize(Size size) {
    if (size != maximumSize_) {
        maximumSize_ = size;
        invalidateLayout();
    }
}

void Widget::setStretch(float stretch) {
    if (stretch != stretch_) {
        stretch_ = stretch;
        invalidateLayout();
    }
}

void Widget::setAlignment(Alignment horizontal, Alignment vertical) {
    if (horizontal != horizontalAlignment_ || vertical != verticalAlignment_) {
        horizontalAlignment_ = horizontal;
        verticalAlignment_ = vertical;
        invalidateLayout();
    }
}

void Widget::setLayoutDirection(LayoutDirection direction) {
    if (direction != direction_) {
        direction_ = direction;
        // everything in it, mirrored: laid out again, not only what changed
        invalidateLayout();
        if (UiRoot* r = root())
            r->invalidateLayout();
    }
}

bool Widget::rightToLeft() const {
    for (const Widget* w = this; w; w = w->parent_) {
        if (w->direction_ != LayoutDirection::Inherit)
            return w->direction_ == LayoutDirection::RightToLeft;
    }
    const UiRoot* r = root();
    return r && r->rightToLeft();
}

Size Widget::leastSize() const {
    Size least = minimumSize_;
    if (layout_) {
        const Size children = layout_->leastSize(*this);
        least.width = std::max(least.width, children.width + padding_.horizontal());
        least.height = std::max(least.height, children.height + padding_.vertical());
    }
    return least;
}

Size Widget::measure(Size available) {
    if (!visible_) {
        measureDirty_ = true;       // (none kept: measureEvenHidden measures it again)
        return desiredSize_ = {};
    }
    return measureEvenHidden(available);
}

Size Widget::measureEvenHidden(Size available) {
    const UiRoot* r = root();
    if (r && !measureDirty_ && measuredGeneration_ == r->layoutGeneration() && measuredFor_ == available)
        return desiredSize_;
    measuredFor_ = available;
    measuredGeneration_ = r ? r->layoutGeneration() : 0;
    measureDirty_ = false;
    // Wrap text and measure nested layouts at the width they can actually occupy.
    available.width = std::min(available.width, maximumSize_.width);
    available.height = std::min(available.height, maximumSize_.height);
    const Size inner{std::max(0.0f, available.width - padding_.horizontal()), std::max(0.0f, available.height - padding_.vertical())};
    const Size content = measureContent(inner);
    const Size size{content.width + padding_.horizontal(), content.height + padding_.vertical()};
    desiredSize_ = {std::max(minimumSize_.width, std::min(size.width, maximumSize_.width)),
                    std::max(minimumSize_.height, std::min(size.height, maximumSize_.height))};
    return desiredSize_;
}

void Widget::arrange(const Rect& rect) {
    const bool sameSize = rect.width == bounds_.width && rect.height == bounds_.height;
    bounds_ = rect;
    // the same size, nothing changed in it: moved (or not at all); what is in it stays where it is in it
    const UiRoot* r = root();
    const std::uint64_t generation = r ? r->layoutGeneration() : 0;
    if (sameSize && !arrangeDirty_ && arrangedGeneration_ == generation && generation != 0)
        return;
    arrangeDirty_ = false;
    arrangedGeneration_ = generation;
    arrangeContent(contentRect());
}

void Widget::rearrange() {
    arrangeDirty_ = false;
    arrangeContent(contentRect());
}

Size Widget::measureContent(Size available) {
    if (layout_)
        return layout_->measure(*this, available);
    Size result;
    for (const auto& child : children_) {
        if (!child->visible_)
            continue;
        const Insets m = child->margin_;
        const Size s = child->measure({std::max(0.0f, available.width - m.horizontal()), std::max(0.0f, available.height - m.vertical())});
        result.width = std::max(result.width, s.width + m.horizontal());
        result.height = std::max(result.height, s.height + m.vertical());
    }
    return result;
}

void Widget::arrangeContent(const Rect& content) {
    if (layout_) {
        layout_->arrange(*this, content);
        return;
    }
    const bool rtl = rightToLeft();
    for (const auto& child : children_) {
        if (child->visible_)
            arrangeInCell(*child, content, rtl);
    }
}

void Widget::invalidateLayout() {
    // it and its ancestors (every one: one that was hidden may have kept its mark), not the rest
    Widget* top = this;
    for (Widget* w = this; w; w = w->parent_) {
        w->measureDirty_ = w->arrangeDirty_ = true;
        top = w;
    }
    if (top->uiRoot_)
        top->uiRoot_->requestLayout();
}

void Widget::invalidatePaint() {
    for (const Widget* w = this; w; w = w->parent_) {
        // A departing dock page still paints until its fade ends.
        if (!w->visible_ && !(w->parent_ && w->parent_->paintsHiddenChild(*w)))
            return;
        if (w->uiRoot_)
            w->uiRoot_->invalidatePaint();
    }
}

// ---- state ----

void Widget::setVisible(bool visible) {
    if (visible == visible_)
        return;
    visible_ = visible;
    if (UiRoot* r = root(); r && !visible)
        r->forget(*this);
    invalidateLayout();
    if (!parent_ || parent_->visibleInTree())
        notifyVisibleChanged(visible);
}

bool Widget::visibleInTree() const {
    for (const Widget* w = this; w; w = w->parent_) {
        if (!w->visible_)
            return false;
    }
    return true;
}

void Widget::notifyVisibleChanged(bool visible) {
    onVisibleChanged(visible);
    for (const auto& child : children_) {
        if (child->visible_)        // a hidden one stays hidden
            child->notifyVisibleChanged(visible);
    }
}

void Widget::setEnabled(bool enabled) {
    if (enabled == enabled_)
        return;
    enabled_ = enabled;
    if (UiRoot* r = root(); r && !enabled)
        r->forget(*this);
    invalidatePaint();
}

bool Widget::enabledInTree() const {
    for (const Widget* w = this; w; w = w->parent_) {
        if (!w->enabled_)
            return false;
    }
    return true;
}

void Widget::setClipsChildren(bool clips) {
    if (clips != clipsChildren_) {
        clipsChildren_ = clips;
        invalidatePaint();
    }
}

bool Widget::hasFocus() const {
    const UiRoot* r = root();
    return r && r->focusWidget() == this;
}

void Widget::focus() {
    if (UiRoot* r = root())
        r->setFocus(this);
}

void Widget::scrollIntoView() {
    // from the nearest scroll area out: each one moves what is in it, so the place is taken again at each level
    for (Widget* ancestor = parent_; ancestor; ancestor = ancestor->parent_) {
        const Point origin = mapToRoot({}) - ancestor->mapToRoot({});
        ancestor->revealArea({origin.x, origin.y, bounds_.width, bounds_.height});
    }
}

} // namespace glw
