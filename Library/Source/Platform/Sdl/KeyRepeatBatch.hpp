// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace glw::platform::sdl {

// SDL can synthesize a whole backlog of repeats in a single event pump on
// Wayland. Keep one down per held key in that batch. Physical presses always
// pass, including rapid retyping of the same character.
class KeyRepeatBatch {
public:
    bool drop(std::uint32_t window, std::uint32_t code, bool repeat, bool held) {
        const bool duplicate = seen_ && window == window_ && code == code_;
        seen_ = true;
        window_ = window;
        code_ = code;
        return repeat && (!held || duplicate);
    }

private:
    std::uint32_t window_ = 0;
    std::uint32_t code_ = 0;
    bool seen_ = false;
};

} // namespace glw::platform::sdl
