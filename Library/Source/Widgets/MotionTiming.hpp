// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

namespace glw::motion {

inline float phase(float progress, float start, float end) {
    if (progress >= end) return 1;
    if (progress <= start) return 0;
    return (progress - start) / (end - start);
}

struct Variation {
    float start;
    float amount;
};

// The same piece keeps its values throughout one transition.
inline Variation vary(std::uint32_t key, std::uint32_t sequence) {
    std::uint32_t bits = key + 0x9e3779b9u * sequence;
    bits = (bits ^ (bits >> 16)) * 0x7feb352du;
    bits = (bits ^ (bits >> 15)) * 0x846ca68bu;
    bits ^= bits >> 16;
    return {static_cast<float>(bits & 0xffffu) / 65535.0f, static_cast<float>(bits >> 16) / 65535.0f};
}

} // namespace glw::motion
