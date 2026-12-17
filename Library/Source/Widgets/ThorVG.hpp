// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <thorvg.h>

namespace glw::detail {
// A single synchronous rasterizer lifetime shared by icons and image views.
inline void startThorVG() {
    struct Started {
        Started() { tvg::Initializer::init(0); }
        ~Started() { tvg::Initializer::term(); }
    };
    static Started started;
}
} // namespace glw::detail
