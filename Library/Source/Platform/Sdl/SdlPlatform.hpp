// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// The platform on SDL3. Its events are SDL's turned into GLWidgets' (Event.hpp): SDL's window coordinates are pixels on some
// systems (Windows) and points on others (macOS, Wayland), what comes out is in dips everywhere.
#include <GLWidgets/Platform/Platform.hpp>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>

#include <array>
#include <atomic>
#include <deque>
#include <memory>
#include <string>

namespace glw::platform::sdl {

class WaylandDrag;

class SdlPlatform final : public Platform {
public:
#ifdef GLW_OPENGL_FALLBACK
    bool openGlWindows = false;
#endif
    SdlPlatform();
    ~SdlPlatform() override;

    std::string_view name() const override { return name_; }
    std::unique_ptr<Window> createWindow(const WindowDesc& desc) override;
    bool pollEvent(Event& event) override;
    void waitForEvents(std::optional<std::chrono::milliseconds> timeout) override;
    void wakeUp() override;
    void setExposeHandler(std::function<void(WindowId)> handler) override;
    void setMoveHandler(std::function<void(WindowId)> handler) override;
    bool placesWindows() const override;
    bool waylandNeedsAlpha() const { return waylandNeedsAlpha_; }
    bool composesWindowOpacity() const {
#ifdef GLW_OPENGL_FALLBACK
        return openGlWindows && waylandNeedsAlpha_;
#else
        return false;
#endif
    }
    bool supportsSystemDrag() const override;
    bool startDrag(Window& from) override;
    Point mousePosition() const override;
    bool mouseHeld() const override;
    void captureMouse(bool capture) override;
    void setCursor(Cursor cursor) override;
    bool savePng(const std::string& path, PixelSize size, std::span<const std::uint32_t> pixels, std::string* error) override;
    std::string clipboardText() const override;
    void setClipboardText(std::string_view text) override;
    bool ownsClipboardText() const override { return ownsClipboard_; }
    std::optional<bool> systemDark() const override;
    void showFileDialog(const FileDialogRequest& request, std::function<void(FileDialogResult)> done) override;
    std::string preferencesFolder(std::string_view organization, std::string_view application) const override;

    // SdlWindow: the windows there are, which must all be gone before the platform
    void windowCreated() { ++windows_; }
    void windowDestroyed() { --windows_; }

private:
    bool translate(const SDL_Event& in, Event& out) const;      // false for an event GLWidgets does not report
    // SDL's event watch: it sees events as they are made, from inside the system's loops too
    static bool SDLCALL watch(void* data, SDL_Event* event);

    std::string name_;
    Uint32 wakeUpEvent_ = 0;
    int windows_ = 0;
    std::function<void(WindowId)> exposeHandler_;
    std::function<void(WindowId)> moveHandler_;
    mutable Uint64 preciseWheel_ = 0;       // when the wheel last turned by a fraction of a step (nanoseconds)
    // A key's repeat that comes long after it was due (made up at once for a while the program did not read its events:
    // Wayland's repeats are SDL's own), and the text it types: dropped
    mutable bool lateRepeat_ = false;
    bool watching_ = false;
    std::atomic<bool> ownsClipboard_{false};
    bool waylandNeedsAlpha_ = false;
    std::array<SDL_Cursor*, cursorCount> cursors_{};       // made the first time they are shown
    Cursor cursor_ = Cursor::Arrow;
#ifdef GLW_HAVE_WAYLAND
    std::unique_ptr<WaylandDrag> wayland_;  // Wayland's drag-and-drop between its windows (none: not Wayland)
#endif
    std::deque<Event> pending_;             // ... its events, before SDL's
};

} // namespace glw::platform::sdl
