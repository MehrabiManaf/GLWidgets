// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/Range.hpp>
#include <functional>

namespace glw {

class GLW_EXPORT Slider : public Range {
public:
    struct Props {
        double minimum = 0, maximum = 100, value = 0;
        double step = 1; // zero allows continuous dragging
        Orientation orientation = Orientation::Horizontal;
        std::function<void(double)> onChanged;
    };
    Slider();
    explicit Slider(Props props);
    void setStep(double step);
    double step() const { return step_; }
    void setOnChanged(std::function<void(double)> handler) { onChanged_ = std::move(handler); }

protected:
    void paint(PaintContext& context) override;
    void onPreviewMouse(MouseEvent& event) override;
    void onMouse(MouseEvent& event) override;
    void onKey(KeyEvent& event) override;
    void onFocusChanged(bool focused) override;
    void onHoverChanged(bool) override { invalidatePaint(); }

private:
    float radius() const;
    void position(Point at);
    void change(double value);
    void advance(int steps);
    double step_ = 1;
    bool dragging_ = false;
    std::function<void(double)> onChanged_;
};

} // namespace glw
