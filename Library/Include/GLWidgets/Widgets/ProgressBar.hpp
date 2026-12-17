// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/Range.hpp>

namespace glw {

class GLW_EXPORT ProgressBar : public Range {
public:
    struct Props {
        double minimum = 0, maximum = 100, value = 0;
        Orientation orientation = Orientation::Horizontal;
        bool showPercentage = true;
    };
    ProgressBar();
    explicit ProgressBar(Props props);
    void setShowPercentage(bool show);
    bool showPercentage() const { return showPercentage_; }

protected:
    Size measureContent(Size available) override;
    void paint(PaintContext& context) override;

private:
    bool showPercentage_;
};

} // namespace glw
