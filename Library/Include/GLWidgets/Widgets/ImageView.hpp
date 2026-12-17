// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/ImageStore.hpp>
#include <GLWidgets/Widgets/Widget.hpp>
#include <string_view>
#include <vector>

namespace glw {

class GLW_EXPORT ImageView : public Widget {
public:
    enum class Fit { Contain, Cover, Stretch, Original };
    ImageView();
    // PNG, JPEG or SVG data. A failed load leaves the current image intact.
    bool setImage(std::string_view bytes);
    void clear();
    PixelSize imageSize() const { return size_; }
    void setFit(Fit fit);
    Fit fit() const { return fit_; }
    // Position within the available space, from start (0) to end (1).
    void setPosition(float horizontal, float vertical);

protected:
    Size measureContent(Size available) override;
    void paint(PaintContext& context) override;
    void onRootChanged() override { texture_ = {}; }

private:
    PixelSize size_{}, rasterSize_{};
    std::vector<std::uint32_t> pixels_;
    ImageStore::Image texture_;
    Fit fit_ = Fit::Contain;
    float x_ = 0.5f, y_ = 0.5f;
};

} // namespace glw
