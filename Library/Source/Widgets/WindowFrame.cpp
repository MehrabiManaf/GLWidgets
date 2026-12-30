// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/WindowFrame.hpp>

#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Label.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <utility>
#include <vector>

namespace glw {

namespace {

float menuTitleGap(const Widget& start) {
    const auto* menu = dynamic_cast<const MenuBar*>(&start);
    return menu && menu->visible() && !menu->menus().empty() ? 13.0f : 0.0f;
}

UiHost* hostOf(const Widget& widget) {
    const UiRoot* root = widget.root();
    return root ? root->host() : nullptr;
}

} // namespace

// ---- window buttons ----

WindowButton::WindowButton(WindowButtonKind kind) : kind_(kind) {
    // the system's to know of (Windows 11's snap layouts over it)
    if (kind == WindowButtonKind::Maximize)
        setWindowArea(platform::HitArea::MaximizeButton);
}

Size WindowButton::measureContent(Size) {
    const UiContext* ui = context();
    return ui ? Size{ui->theme.windowButton.width, ui->theme.titleBar.height} : Size{46, 32};
}

void WindowButton::onHoverChanged(bool) {
    invalidatePaint();
}

void WindowButton::onMouse(MouseEvent& event) {
    if (event.button != platform::MouseButton::Left || event.type == MouseEventType::Move || event.type == MouseEventType::Wheel)
        return;
    event.handled = true;
    if (event.type == MouseEventType::Press) {
        pressed_ = true;
        invalidatePaint();
        return;
    }
    const bool wasPressed = std::exchange(pressed_, false);
    invalidatePaint();
    UiHost* host = hostOf(*this);
    if (!wasPressed || !host || !Rect{0, 0, size().width, size().height}.contains(event.position))
        return;
    switch (kind_) {
    case WindowButtonKind::Minimize: host->minimizeWindow(); break;
    case WindowButtonKind::Maximize: host->toggleMaximizeWindow(); break;
    case WindowButtonKind::Close: host->requestClose(); break;
    }
}

void WindowButton::paint(PaintContext& context) {
    const WindowButtonStyle& style = context.ui.theme.windowButton;
    paint::Painter& p = context.painter;
    const Rect r{0, 0, size().width, size().height};
    const VisualState state{.hovered = hovered(), .pressed = pressed_ && hovered()};
    const Color background = (kind_ == WindowButtonKind::Close ? style.closeBackground : style.background).resolve(state);
    p.fillRect(r, background);
    const Point c = r.center();
    const Color glyph = style.glyph;
    // what is behind the glyph, to hide the back window of the restore glyph with
    const Color behind = background.a >= 1 ? background : context.ui.theme.titleBar.background;
    switch (kind_) {
    case WindowButtonKind::Minimize:
        p.drawLine({c.x - 5, c.y}, {c.x + 5, c.y}, 1, glyph);
        break;
    case WindowButtonKind::Maximize: {
        const UiHost* host = hostOf(*this);
        if (host && host->windowState() == platform::WindowState::Maximized) {
            // two windows, one behind the other: restore
            p.strokeRoundedRect({c.x - 3, c.y - 5, 8, 8}, 1, 1, glyph);
            p.fillRect({c.x - 5, c.y - 3, 8, 8}, behind);
            p.strokeRoundedRect({c.x - 5, c.y - 3, 8, 8}, 1, 1, glyph);
        } else {
            p.strokeRoundedRect({c.x - 5, c.y - 5, 10, 10}, 1, 1, glyph);
        }
        break;
    }
    case WindowButtonKind::Close:
        p.drawLine({c.x - 5, c.y - 5}, {c.x + 5, c.y + 5}, 1, glyph);
        p.drawLine({c.x - 5, c.y + 5}, {c.x + 5, c.y - 5}, 1, glyph);
        break;
    }
}

// ---- title bar ----

TitleBar::TitleBar() {
    setWindowArea(platform::HitArea::Caption);
    setSizePolicy(SizePolicy::Automatic, SizePolicy::Fixed);
    auto title = std::make_unique<Label>(Label::Props{.elide = true});
    title->setMargin({12, 0, 12, 0});
    title_ = title.get();
    center_ = &addChild(std::move(title));
    start_ = &addChild(std::make_unique<Widget>());

    auto buttons = std::make_unique<Widget>();
    buttons->setLayout(std::make_unique<StackLayout>(Orientation::Horizontal));
    buttons->setHitTestVisible(false);      // between the buttons, the caption
    for (WindowButtonKind kind : {WindowButtonKind::Minimize, WindowButtonKind::Maximize, WindowButtonKind::Close})
        buttons->add(std::make_unique<WindowButton>(kind));
    buttons_ = &addChild(std::move(buttons));
}

void TitleBar::setTitle(LocalizedText title) {
    if (title_)
        title_->setText(std::move(title));
}

void TitleBar::setCenter(std::unique_ptr<Widget> center) {
    removeChild(*center_);
    title_ = nullptr;
    center_ = center ? &addChild(std::move(center), 0) : &addChild(std::make_unique<Widget>(), 0);
}

void TitleBar::setStart(std::unique_ptr<Widget> start) {
    removeChild(*start_);
    start_ = &addChild(start ? std::move(start) : std::make_unique<Widget>());
    invalidateLayout();
}

void TitleBar::onRootChanged() {
    onStyleChanged();
}

void TitleBar::onStyleChanged() {
    const UiContext* ui = context();
    if (!ui)
        return;
    if (title_)
        title_->setColor(ui->theme.titleBar.title);
    // the order of the system: close first at the start (macOS), close last at the end (elsewhere)
    std::vector<WindowButtonKind> order =
        ui->theme.frame.buttonsAtStart
            ? std::vector{WindowButtonKind::Close, WindowButtonKind::Minimize, WindowButtonKind::Maximize}
            : std::vector{WindowButtonKind::Minimize, WindowButtonKind::Maximize, WindowButtonKind::Close};
    if (parent() && !parent()->maximizable())
        std::erase(order, WindowButtonKind::Maximize);
    std::vector<WindowButtonKind> current;
    for (const auto& child : buttons_->children())
        current.push_back(static_cast<const WindowButton&>(*child).kind());
    if (current == order)
        return;
    while (!buttons_->children().empty())
        buttons_->removeChild(*buttons_->children().front());
    for (WindowButtonKind kind : order)
        buttons_->add(std::make_unique<WindowButton>(kind));
}

Size TitleBar::measureContent(Size available) {
    const UiContext* ui = context();
    const Size buttons = buttons_->measure(available);
    const float gap = menuTitleGap(*start_);
    const Size start = start_->measure({std::max(0.0f, available.width - buttons.width - gap), available.height});
    const Insets m = center_->margin();
    const Size center = center_->measure({std::max(0.0f, available.width - buttons.width - start.width - gap - m.horizontal()),
                                         available.height});
    const float height = std::max({ui ? ui->theme.titleBar.height : 32.0f, buttons.height, start.height, center.height + m.vertical()});
    return {buttons.width + start.width + gap + center.width + m.horizontal(), height};
}

void TitleBar::arrangeContent(const Rect& content) {
    const UiContext* ui = context();
    const bool rtl = rightToLeft();
    // at the start or at the end, as the theme says; the start is on the right in right to left
    const bool atStart = ui && ui->theme.frame.buttonsAtStart;
    const bool left = atStart != rtl;
    const float width = std::min(buttons_->desiredSize().width, content.width);
    const Rect buttons{left ? content.x : content.right() - width, content.y, width, content.height};
    arrangeInCell(*buttons_, buttons, rtl);
    Rect rest{left ? content.x + width : content.x, content.y, content.width - width, content.height};
    // its start: at the start side of what the buttons leave
    // Leave room for document tabs and a draggable caption beside long menus.
    const float menuLimit = title_ ? rest.width : rest.width * 0.6f;
    const float gap = std::min(menuTitleGap(*start_), menuLimit);
    const float start = std::min(start_->desiredSize().width, menuLimit - gap);
    start_->arrange({rtl ? rest.right() - start : rest.x, rest.y, start, rest.height});
    rest.width -= start + gap;
    if (!rtl)
        rest.x += start + gap;
    arrangeInCell(*center_, rest, rtl);
}

void TitleBar::paint(PaintContext& context) {
    context.painter.fillRect({0, 0, size().width, size().height}, context.ui.theme.titleBar.background);
    const float gap = menuTitleGap(*start_);
    const Rect menu = start_->bounds();
    if (gap <= 0 || menu.width <= 0)
        return;
    const float x = rightToLeft() ? menu.x - gap / 2 : menu.right() + gap / 2;
    const float inset = menu.height * 0.2f;
    const auto& palette = context.ui.theme.palette;
    context.painter.drawLine({x, menu.y + inset}, {x, menu.bottom() - inset}, 1.0f,
                             mix(palette.border, palette.mutedText, 0.45f));
}

// ---- frame ----

WindowFrame::WindowFrame(std::unique_ptr<Widget> content, bool resizable) : resizable_(resizable) {
    setLayout(std::make_unique<StackLayout>(Orientation::Vertical));
    titleBar_ = &add(std::make_unique<TitleBar>());
    setContent(std::move(content));
}

Size WindowFrame::greatestSize(Size available) const {
    if (!content_) return maximumSize();
    const auto inset = padding();
    const auto margin = content_->margin();
    float extraHeight = inset.vertical() + margin.vertical(), minimumWidth = 0;
    for (const auto& child : children()) {
        if (child.get() == content_ || !child->visible()) continue;
        extraHeight += child->desiredSize().height + child->margin().vertical();
        minimumWidth = std::max(minimumWidth, child->leastSize().width + child->margin().horizontal());
    }
    const auto limit = content_->maximumLayoutSize({std::max(0.0f, available.width - inset.horizontal() - margin.horizontal()),
        std::max(0.0f, available.height - extraHeight)});
    return {std::min(maximumSize().width, std::max(minimumWidth, limit.width + inset.horizontal() + margin.horizontal())),
        std::min(maximumSize().height, limit.height + extraHeight)};
}

void WindowFrame::setContent(std::unique_ptr<Widget> content) {
    if (content_)
        removeChild(*content_);
    if (!content)
        content = std::make_unique<Widget>();
    content->setStretch(1);     // all that the title bar leaves
    // above the status bar, if there is one
    std::size_t at = children().size();
    for (std::size_t i = 0; i < children().size(); ++i) {
        if (children()[i].get() == statusBar_)
            at = i;
    }
    content_ = &addChild(std::move(content), at);
    onStyleChanged();
}

MenuBar& WindowFrame::setMenuBar(std::unique_ptr<MenuBar> menuBar, MenuBarPlacement placement) {
    // out of where it was
    if (menuBar_) {
        if (menuBar_->parent() == titleBar_)
            titleBar_->setStart(nullptr);
        else
            removeChild(*menuBar_);
        menuBar_ = nullptr;
    }
    if (!menuBar)
        menuBar = std::make_unique<MenuBar>();
    MenuBar& bar = *menuBar;
    if (placement == MenuBarPlacement::TitleBar) {
        titleBar_->setStart(std::move(menuBar));
    } else {
        bar.setAlignment(Alignment::Stretch, Alignment::Start);
        addChild(std::move(menuBar), 1);            // under the title bar
    }
    menuBar_ = &bar;
    return bar;
}

ToolBar& WindowFrame::setToolBar(std::unique_ptr<ToolBar> toolBar) {
    if (toolBar_)
        removeChild(*toolBar_);
    if (!toolBar)
        toolBar = std::make_unique<ToolBar>();
    // under the title bar and the menu bar in its row
    const std::size_t at = menuBar_ && menuBar_->parent() == this ? 2 : 1;
    toolBar_ = &static_cast<ToolBar&>(addChild(std::move(toolBar), at));
    return *toolBar_;
}

StatusBar& WindowFrame::setStatusBar(std::unique_ptr<StatusBar> statusBar) {
    if (statusBar_)
        removeChild(*statusBar_);
    if (!statusBar)
        statusBar = std::make_unique<StatusBar>();
    statusBar_ = &static_cast<StatusBar&>(addChild(std::move(statusBar)));      // the last: along the bottom
    return *statusBar_;
}

void WindowFrame::onRootChanged() {
    onStyleChanged();
}

void WindowFrame::onStyleChanged() {
    // a little of the window's background around its content: panels on it are islands
    const UiContext* ui = context();
    const float inset = ui ? ui->theme.frame.contentInset : 0.0f;
    if (content_)
        content_->setMargin(Insets::all(inset));
}

void WindowFrame::paint(PaintContext& context) {
    // (a style's backdrop where it has one: for its glass to show)
    if (const std::optional<paint::Backdrop>& backdrop = context.ui.theme.backdrop)
        context.painter.fillBackdrop({0, 0, size().width, size().height}, *backdrop);
    else
        context.painter.fillRect({0, 0, size().width, size().height}, context.ui.theme.frame.background);
}

std::optional<platform::HitArea> WindowFrame::frameHitArea(Point p) const {
    using platform::HitArea;
    const UiHost* host = hostOf(*this);
    const UiContext* ui = context();
    if (!resizable_ || !host || !ui || host->windowState() != platform::WindowState::Normal)
        return std::nullopt;
    const float border = ui->theme.frame.resizeBorder;
    const Size s = size();
    const bool left = p.x < border, right = p.x >= s.width - border;
    const bool top = p.y < border, bottom = p.y >= s.height - border;
    if (top && left) return HitArea::ResizeTopLeft;
    if (top && right) return HitArea::ResizeTopRight;
    if (bottom && left) return HitArea::ResizeBottomLeft;
    if (bottom && right) return HitArea::ResizeBottomRight;
    if (top) return HitArea::ResizeTop;
    if (bottom) return HitArea::ResizeBottom;
    if (left) return HitArea::ResizeLeft;
    if (right) return HitArea::ResizeRight;
    return std::nullopt;
}

} // namespace glw
