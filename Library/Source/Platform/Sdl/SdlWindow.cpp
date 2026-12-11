// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include "Platform/Sdl/SdlWindow.hpp"

#include "Platform/Sdl/SdlPlatform.hpp"

#include <GLWidgets/Core/Assert.hpp>
#include <GLWidgets/Core/Error.hpp>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_keyboard.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <windowsx.h>
#endif

#include <algorithm>
#include <bit>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace glw::platform::sdl {

namespace {

// A length of dips in the window's units (`f` dips each): rounded up, so that what was measured to fit does (a popup of
// a text one line long; rounded to the nearest, it may lose part of a pixel, and the text wraps).
int sizeInUnits(float dips, float f) {
    return std::max(1, static_cast<int>(std::ceil(dips / f - 0.01f)));
}

#ifdef _WIN32
HWND hwndOf(SDL_Window* window) {
    return static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
}

// A borderless window's messages before SDL's: its maximize button the system's maximize button (HTMAXBUTTON: Windows 11
// shows its snap layouts over it), the mouse over it given back to SDL as the application's (a move, a press, a release),
// so that the button lights and works as it does elsewhere.
LRESULT CALLBACK frameProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto* window = reinterpret_cast<SdlWindow*>(data);
    const auto client = [&] {
        POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &p);
        return MAKELPARAM(p.x, p.y);
    };
    switch (message) {
    case WM_SIZING: {
        auto* rectangle = reinterpret_cast<RECT*>(lParam);
        const float scale = window->scale();
        RECT outer{}, clientArea{};
        GetWindowRect(hwnd, &outer);
        GetClientRect(hwnd, &clientArea);
        const LONG borderWidth = outer.right - outer.left - clientArea.right;
        const LONG borderHeight = outer.bottom - outer.top - clientArea.bottom;
        const auto size = window->constrainedSize({(rectangle->right - rectangle->left - borderWidth) / scale,
            (rectangle->bottom - rectangle->top - borderHeight) / scale});
        const LONG width = static_cast<LONG>(std::ceil(size.width * scale)) + borderWidth;
        const LONG height = static_cast<LONG>(std::ceil(size.height * scale)) + borderHeight;
        const bool left = wParam == WMSZ_LEFT || wParam == WMSZ_TOPLEFT || wParam == WMSZ_BOTTOMLEFT;
        const bool top = wParam == WMSZ_TOP || wParam == WMSZ_TOPLEFT || wParam == WMSZ_TOPRIGHT;
        if (left) rectangle->left = rectangle->right - width;
        else rectangle->right = rectangle->left + width;
        if (top) rectangle->top = rectangle->bottom - height;
        else rectangle->bottom = rectangle->top + height;
        return TRUE;
    }
    case WM_SYSCOMMAND:
        if (!window->maximizable() && (wParam & 0xfff0) == SC_MAXIMIZE) return 0;
        break;
    case WM_NCHITTEST: {
        POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ScreenToClient(hwnd, &p);
        const float scale = window->scale();
        if (window->hitAreaAt({static_cast<float>(p.x) / scale, static_cast<float>(p.y) / scale}) == HitArea::MaximizeButton)
            return HTMAXBUTTON;
        break;
    }
    case WM_NCMOUSEMOVE:
        if (wParam == HTMAXBUTTON) {
            // told when it leaves the button; the move the application's (and on to the system: its snap layouts)
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
            TrackMouseEvent(&track);
            SendMessageW(hwnd, WM_MOUSEMOVE, 0, client());
        }
        break;
    case WM_MOUSELEAVE: {
        // out of the inside onto the maximize button: still over the application's (SDL would take the mouse as gone)
        POINT p;
        GetCursorPos(&p);
        if (SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) == HTMAXBUTTON)
            return 0;
        break;
    }
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONDBLCLK:
        if (!window->maximizable() && wParam == HTCAPTION && message == WM_NCLBUTTONDBLCLK) return 0;
        if (wParam == HTMAXBUTTON) {
            SendMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, client());
            return 0;       // not the system's: it would maximize the window itself
        }
        break;
    case WM_NCLBUTTONUP:
        if (wParam == HTMAXBUTTON) {
            SendMessageW(hwnd, WM_LBUTTONUP, 0, client());
            return 0;
        }
        break;
    case WM_NCMOUSELEAVE: {
        // off the maximize button and out of the window: gone (into the window: its own moves say where)
        POINT p;
        GetCursorPos(&p);
        if (WindowFromPoint(p) != hwnd)
            PostMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
        break;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, frameProc, 1);
        break;
    default:
        break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
#endif

} // namespace

#ifdef _WIN32
// Layered SDL windows support opacity, but DWM does not apply its live blur to
// that layer. Keep a non-interactive composition window immediately behind it.
class WindowsBackdrop {
public:
    explicit WindowsBackdrop(HWND foreground) : foreground_(foreground) {
        if (!foreground_) return;
        struct Accent { int state, flags; DWORD color; int animation; };
        struct Attribute { int id; void* data; std::size_t size; };
        using ApplyAttribute = BOOL(WINAPI*)(HWND, Attribute*);
        static const auto apply = std::bit_cast<ApplyAttribute>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
        if (!apply) return;

        constexpr DWORD styles = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_NOREDIRECTIONBITMAP;
        window_ = CreateWindowExW(styles, L"Static", nullptr, WS_POPUP, 0, 0, 1, 1,
                                 nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!window_) return;
        constexpr int blurBehind = 3;
        constexpr int accentPolicy = 19;
        Accent accent{blurBehind, 0, 0, 0};
        Attribute attribute{accentPolicy, &accent, sizeof accent};
        if (!apply(window_, &attribute) || !SetWindowSubclass(window_, backdropProc, 1, 0) ||
            !SetWindowSubclass(foreground_, foregroundProc, 2, reinterpret_cast<DWORD_PTR>(this))) {
            DestroyWindow(std::exchange(window_, nullptr));
            return;
        }
        DWM_WINDOW_CORNER_PREFERENCE corners{};
        if (SUCCEEDED(DwmGetWindowAttribute(foreground_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners)))
            DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
        sync();
    }

    ~WindowsBackdrop() {
        if (!window_) return;
        if (foreground_) RemoveWindowSubclass(foreground_, foregroundProc, 2);
        DestroyWindow(window_);
    }

private:
    static LRESULT CALLBACK backdropProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        return DefSubclassProc(window, message, wParam, lParam);
    }

    static LRESULT CALLBACK foregroundProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
        auto& backdrop = *reinterpret_cast<WindowsBackdrop*>(data);
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(window, foregroundProc, 2);
            backdrop.foreground_ = nullptr;
            DestroyWindow(std::exchange(backdrop.window_, nullptr));
        }
        const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
        if (backdrop.window_ && (message == WM_WINDOWPOSCHANGED || message == WM_SHOWWINDOW))
            backdrop.sync();
        return result;
    }

    void sync() {
        if (!IsWindowVisible(foreground_) || IsIconic(foreground_)) {
            ShowWindow(window_, SW_HIDE);
            return;
        }
        RECT bounds{};
        if (!GetWindowRect(foreground_, &bounds)) return;
        const bool topmost = (GetWindowLongPtrW(foreground_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
        if (topmost != ((GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0))
            SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_NOSIZE | SWP_NOMOVE);
        SetWindowPos(window_, foreground_, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        // Older Windows rounds popup windows via an explicit region. Mirror it
        // so none of the blur is visible outside the painted window.
        if (const HRGN region = CreateRectRgn(0, 0, 0, 0)) {
            if (GetWindowRgn(foreground_, region) != ERROR && SetWindowRgn(window_, region, FALSE)) {
                shaped_ = true;
            } else {
                DeleteObject(region);
                if (shaped_) SetWindowRgn(window_, nullptr, FALSE);
                shaped_ = false;
            }
        }
    }

    HWND foreground_;
    HWND window_ = nullptr;
    bool shaped_ = false;
};
#endif

SdlWindow::SdlWindow(SdlPlatform& platform, const WindowDesc& desc) : platform_(platform) {
    GLW_EXPECTS(desc.size.width > 0 && desc.size.height > 0);
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (platform_.composesWindowOpacity())
        flags |= SDL_WINDOW_TRANSPARENT;
#ifdef GLW_OPENGL_FALLBACK
    if (platform.openGlWindows) flags |= SDL_WINDOW_OPENGL;
#endif
    if (desc.resizable)
        flags |= SDL_WINDOW_RESIZABLE;
    if (desc.borderless)
        flags |= SDL_WINDOW_BORDERLESS;
    if (desc.tool)
        flags |= SDL_WINDOW_UTILITY;
    if (desc.overlay)
        flags |= SDL_WINDOW_UTILITY | SDL_WINDOW_ALWAYS_ON_TOP | SDL_WINDOW_NOT_FOCUSABLE;
    if (desc.popupOf) {
        // in the parent's units, from its corner: a popup has the parent's scale
        popupOf_ = dynamic_cast<SdlWindow*>(desc.popupOf);
        GLW_EXPECTS(popupOf_ != nullptr);
        const float f = dipsPerUnit(popupOf_->window_);
        const Point at = desc.position.value_or(Point{});
        flags = (flags & (SDL_WINDOW_OPENGL | SDL_WINDOW_TRANSPARENT)) | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                (desc.tooltip ? SDL_WINDOW_TOOLTIP : SDL_WINDOW_POPUP_MENU);
        window_ = SDL_CreatePopupWindow(popupOf_->window_, static_cast<int>(std::lround(at.x / f)), static_cast<int>(std::lround(at.y / f)),
                                        sizeInUnits(desc.size.width, f), sizeInUnits(desc.size.height, f), flags);
        if (!window_)
            throw Error(std::string("SDL_CreatePopupWindow: ") + SDL_GetError());
        platform_.windowCreated();
        return;
    }
    window_ = SDL_CreateWindow(desc.title.c_str(), static_cast<int>(desc.size.width), static_cast<int>(desc.size.height), flags);
    if (!window_)
        throw Error(std::string("SDL_CreateWindow: ") + SDL_GetError());
    // SDL made it in its window coordinates, not dips everywhere: now that the window has a screen (and so a scale), give it
    // the size asked for, and center it again with that size
    setSize(desc.size);
    if (desc.position) {
        setPosition(*desc.position);
        keepOnScreens();
    } else {
        SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    if (desc.borderless && !desc.overlay)
        framed();
#ifdef _WIN32
    if (!desc.overlay && !desc.popupOf)
        if (const auto hwnd = hwndOf(window_))
            SetWindowSubclass(hwnd, frameProc, 1, reinterpret_cast<DWORD_PTR>(this));
#endif
    platform_.windowCreated();
}

void SdlWindow::framed() {
#ifdef _WIN32
    const HWND hwnd = hwndOf(window_);
    if (!hwnd)
        return;
    // the system's shadow around it: its frame (none shows: SDL gives it no room) extended into it
    const MARGINS margins{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    // Windows 11 (where its corners can be asked for): its snap layouts over the maximize button
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_DEFAULT;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners);
#endif
}

void SdlWindow::keepOnScreens() {
    // the screens' usable areas, in its coordinates (where windows can be placed: not Wayland's)
    if (!platform_.placesWindows())
        return;
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    std::vector<Rect> screens;
    for (int i = 0; displays && i < count; ++i) {
        SDL_Rect r{};
        if (SDL_GetDisplayUsableBounds(displays[i], &r))
            screens.push_back({static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)});
    }
    SDL_free(displays);
    const Point at = position();
    const Size size = screenSize();
    const Rect placed = keptOnScreens({at.x, at.y, size.width, size.height}, screens, 32 / dipsPerUnit(window_));
    if (placed.width != size.width || placed.height != size.height)
        SDL_SetWindowSize(window_, static_cast<int>(placed.width), static_cast<int>(placed.height));
    if (placed.x != at.x || placed.y != at.y)
        SDL_SetWindowPosition(window_, static_cast<int>(placed.x), static_cast<int>(placed.y));
}

HitArea SdlWindow::hitAreaAt(Point point) const {
    if (!hitTest_)
        return HitArea::Client;
    try {
        return hitTest_(point);
    } catch (...) {
        return HitArea::Client;         // (called by the system: nothing may be thrown through it)
    }
}

SdlWindow::~SdlWindow() {
#ifdef _WIN32
    backdrop_.reset();
#endif
    SDL_DestroyWindow(window_);
    platform_.windowDestroyed();
}

WindowId SdlWindow::id() const {
    return SDL_GetWindowID(window_);
}

void SdlWindow::setTitle(std::string_view title) {
    SDL_SetWindowTitle(window_, std::string(title).c_str());
}

Size SdlWindow::size() const {
    const PixelSize pixels = pixelSize();
    const float s = scale();
    return Size{pixels.width / s, pixels.height / s};
}

Size SdlWindow::constrainedSize(Size proposed) const {
    return resizeConstraint_ ? resizeConstraint_(proposed) : proposed;
}

void SdlWindow::setSize(Size size) {
    size = constrainedSize(size);
    if (size == this->size()) return;
    GLW_EXPECTS(size.width > 0 && size.height > 0);
    const float f = dipsPerUnit(window_);
    SDL_SetWindowSize(window_, sizeInUnits(size.width, f), sizeInUnits(size.height, f));
    if (cornerRadius_ > 0)
        cutCorners();
}

void SdlWindow::setMaximumSize(Size size) {
    const float f = dipsPerUnit(window_);
    SDL_SetWindowMaximumSize(window_, std::isfinite(size.width) ? sizeInUnits(size.width, f) : 0,
        std::isfinite(size.height) ? sizeInUnits(size.height, f) : 0);
}

void SdlWindow::setMinimumSize(Size size) {
    const float f = dipsPerUnit(window_);
    SDL_SetWindowMinimumSize(window_, size.width > 0 ? sizeInUnits(size.width, f) : 0, size.height > 0 ? sizeInUnits(size.height, f) : 0);
}

PixelSize SdlWindow::pixelSize() const {
    PixelSize pixels;
    SDL_GetWindowSizeInPixels(window_, &pixels.width, &pixels.height);
    return pixels;
}

void SdlWindow::show(bool focus) {
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, focus ? "1" : "0");
    SDL_ShowWindow(window_);
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "1");
}

void SdlWindow::hide() {
    SDL_HideWindow(window_);
}

bool SdlWindow::visible() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_HIDDEN) == 0;
}

void SdlWindow::raise() {
    SDL_RaiseWindow(window_);
}

bool SdlWindow::focused() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool SdlWindow::setCornerRadius(float radius) {
#ifdef _WIN32
    auto* hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd)
        return false;
    // Windows 11's: DWM rounds the window, smoothly, and clips what it shows (no hairline of its own: the window draws its
    // edge, as round); square again while it is maximized or snapped; before it, the attribute is not known
    const DWM_WINDOW_CORNER_PREFERENCE corners = radius > 0 ? DWMWCP_ROUND : DWMWCP_DONOTROUND;
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof corners))) {
        const COLORREF border = DWMWA_COLOR_NONE;
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof border);
        cornerRadius_ = 0;
        return radius > 0;
    }
    // before it: a popup's shape cut round (its corners not smoothed); a window stays square (a cut would take its edges'
    // resizing and its shadow)
    if (!popupOf_)
        return false;
    cornerRadius_ = radius;
    cutCorners();
    return radius > 0;
#else
    return false;
#endif
}

void SdlWindow::cutCorners() {
#ifdef _WIN32
    auto* hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window_), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd)
        return;
    if (cornerRadius_ <= 0) {
        SetWindowRgn(hwnd, nullptr, TRUE);
        return;
    }
    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    const int diameter = static_cast<int>(std::lround(2 * cornerRadius_ * scale()));
    // the region is the system's from then on (not deleted here)
    SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter), TRUE);
#endif
}

void SdlWindow::setOpacity(float opacity) {
    if (platform_.composesWindowOpacity())
        compositionOpacity_ = opacity;
    else if (opacity != 1 || SDL_GetWindowOpacity(window_) != 1)
        SDL_SetWindowOpacity(window_, opacity);
}

void SdlWindow::setBackdropBlur(bool enabled) {
#ifdef _WIN32
    if (enabled && !backdrop_)
        backdrop_ = std::make_unique<WindowsBackdrop>(hwndOf(window_));
    else if (!enabled)
        backdrop_.reset();
#else
    (void)enabled;
#endif
}

void SdlWindow::setParent(Window* parent) {
    auto* sdlParent = dynamic_cast<SdlWindow*>(parent);
    SDL_SetWindowParent(window_, sdlParent ? sdlParent->window_ : nullptr);
}

Point SdlWindow::position() const {
    int x = 0, y = 0;
    SDL_GetWindowPosition(window_, &x, &y);
    const Point at{static_cast<float>(x), static_cast<float>(y)};
    return popupOf_ ? popupOf_->position() + at : at;       // a popup's is from its parent's corner
}

void SdlWindow::setPosition(Point position) {
    if (popupOf_)
        position = position - popupOf_->position();
    SDL_SetWindowPosition(window_, static_cast<int>(std::lround(position.x)), static_cast<int>(std::lround(position.y)));
}

Point SdlWindow::toScreen(Point point) const {
    // SDL's window coordinates are the screen's, from the window's corner
    const float f = dipsPerUnit(window_);
    const Point corner = position();
    return {corner.x + point.x / f, corner.y + point.y / f};
}

Point SdlWindow::fromScreen(Point point) const {
    const float f = dipsPerUnit(window_);
    const Point corner = position();
    return {(point.x - corner.x) * f, (point.y - corner.y) * f};
}

Size SdlWindow::screenSize() const {
    int w = 0, h = 0;
    SDL_GetWindowSize(window_, &w, &h);
    return {static_cast<float>(w), static_cast<float>(h)};
}

Rect SdlWindow::usableScreenArea() const {
    SDL_Rect r{};
    if (!SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(popupOf_ ? popupOf_->window_ : window_), &r))
        return {position().x, position().y, screenSize().width, screenSize().height};
    return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w), static_cast<float>(r.h)};
}

WindowState SdlWindow::state() const {
    return stateOf(window_);
}

void SdlWindow::minimize() {
    SDL_MinimizeWindow(window_);
}

void SdlWindow::maximize() {
    if (!maximizable_) return;
    SDL_MaximizeWindow(window_);
}

void SdlWindow::setFullScreen(bool fullScreen) {
    SDL_SetWindowFullscreen(window_, fullScreen);       // the desktop's mode: the screen as it is, no mode change
}

bool SdlWindow::fullScreen() const {
    return (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SdlWindow::restore() {
    SDL_RestoreWindow(window_);
}

void SdlWindow::setHitTest(HitTest hitTest) {
    hitTest_ = std::move(hitTest);
    SDL_SetWindowHitTest(window_, hitTest_ ? &SdlWindow::hitTestCallback : nullptr, this);
}

SDL_HitTestResult SDLCALL SdlWindow::hitTestCallback(SDL_Window* window, const SDL_Point* area, void* data) {
    auto* self = static_cast<SdlWindow*>(data);
    const float f = dipsPerUnit(window);
    HitArea hit = HitArea::Client;
    try {
        hit = self->hitTest_(Point{area->x * f, area->y * f});
    } catch (...) {
        // called by the system from inside SDL: nothing may be thrown through it
    }
    switch (hit) {
    case HitArea::Client: return SDL_HITTEST_NORMAL;
    case HitArea::DockCaption:
        if ((SDL_GetModState() & SDL_KMOD_SHIFT) != 0)
            return SDL_HITTEST_NORMAL;
        [[fallthrough]];
    case HitArea::Caption: return SDL_HITTEST_DRAGGABLE;
    case HitArea::ResizeTopLeft: return SDL_HITTEST_RESIZE_TOPLEFT;
    case HitArea::ResizeTop: return SDL_HITTEST_RESIZE_TOP;
    case HitArea::ResizeTopRight: return SDL_HITTEST_RESIZE_TOPRIGHT;
    case HitArea::ResizeRight: return SDL_HITTEST_RESIZE_RIGHT;
    case HitArea::ResizeBottomRight: return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    case HitArea::ResizeBottom: return SDL_HITTEST_RESIZE_BOTTOM;
    case HitArea::ResizeBottomLeft: return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    case HitArea::ResizeLeft: return SDL_HITTEST_RESIZE_LEFT;
    case HitArea::MaximizeButton: return SDL_HITTEST_NORMAL;       // (the application's: Windows 11's is in frameProc)
    }
    return SDL_HITTEST_NORMAL;
}

WindowState SdlWindow::stateOf(SDL_Window* window) {
    const SDL_WindowFlags flags = window ? SDL_GetWindowFlags(window) : 0;
    if (flags & SDL_WINDOW_MINIMIZED)
        return WindowState::Minimized;
    if (flags & SDL_WINDOW_MAXIMIZED)
        return WindowState::Maximized;
    return WindowState::Normal;
}

void SdlWindow::startTextInput() {
    SDL_StartTextInput(window_);
}

void SdlWindow::stopTextInput() {
    SDL_StopTextInput(window_);
}

void SdlWindow::setTextInputArea(const Rect& area) {
    const float f = dipsPerUnit(window_);       // SDL wants its window coordinates
    const SDL_Rect r{static_cast<int>(std::lround(area.x / f)), static_cast<int>(std::lround(area.y / f)),
                     static_cast<int>(std::lround(area.width / f)), static_cast<int>(std::lround(area.height / f))};
    SDL_SetTextInputArea(window_, &r, 0);
}

float SdlWindow::scaleOf(SDL_Window* window) {
    const float scale = window ? SDL_GetWindowDisplayScale(window) : 0.0f;
    return scale > 0 ? scale : 1.0f;
}

float SdlWindow::dipsPerUnit(SDL_Window* window) {
    if (!window)
        return 1.0f;
    const float density = SDL_GetWindowPixelDensity(window);       // pixels per unit
    return (density > 0 ? density : 1.0f) / scaleOf(window);
}

} // namespace glw::platform::sdl
