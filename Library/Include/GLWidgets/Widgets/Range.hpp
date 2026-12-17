// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Export.hpp>
#include <GLWidgets/Widgets/Layout.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

namespace glw {

// Shared finite interval for value controls. Programmatic changes are silent.
class GLW_EXPORT Range : public Widget {
public:
    double minimum() const { return minimum_; }
    double maximum() const { return maximum_; }
    double value() const { return value_; }
    double fraction() const;
    void setRange(double minimum, double maximum);
    void setValue(double value);
    Orientation orientation() const { return orientation_; }
    void setOrientation(Orientation orientation);

protected:
    Range(double minimum, double maximum, double value, Orientation orientation);
    bool vertical() const { return orientation_ == Orientation::Vertical; }
    Size measureContent(Size available) override;
    Rect fillArea(Rect track) const;

private:
    double minimum_ = 0, maximum_ = 100, value_ = 0;
    Orientation orientation_ = Orientation::Horizontal;
};

} // namespace glw
