// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Core/Color.hpp>

namespace glw {

// Adjust the shade of an icon's ink against an opaque surface. Coverage is applied separately.
inline Color iconInk(Color ink, float backgroundLuminance) {
    const float light = relativeLuminance(ink);
    const float darkest = (backgroundLuminance + 0.05f) / 3 - 0.05f;
    const float lightest = (backgroundLuminance + 0.05f) * 3 - 0.05f;
    if (light <= darkest || light >= lightest) return ink;
    const bool brighten = darkest < 0 || (lightest <= 1 && light >= backgroundLuminance);
    const Color end = brighten ? Color{1, 1, 1, ink.a} : Color{0, 0, 0, ink.a};
    float low = 0, high = 1;
    for (int i = 0; i < 9; ++i) {
        const float mid = (low + high) * 0.5f;
        const float value = relativeLuminance(mix(ink, end, mid));
        if (brighten ? value >= lightest : value <= darkest) high = mid;
        else low = mid;
    }
    return mix(ink, end, high);
}

} // namespace glw
