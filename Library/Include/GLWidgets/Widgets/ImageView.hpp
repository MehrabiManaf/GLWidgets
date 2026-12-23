// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/ImageStore.hpp>
#include <GLWidgets/Widgets/Widget.hpp>
#include <span>
#include <string_view>
#include <vector>

namespace glw {

// Decoded image data for an ImageView or custom painting. Upload once per
// image store. Release the texture when the owner detaches from its root.
class GLW_EXPORT Picture {
public:
    bool load(std::string_view bytes);
    // Top-down, tightly packed premultiplied RGBA8. Copied before returning.
    bool setPixels(PixelSize size, std::span<const std::uint8_t> pixels);
    PixelSize rasterSize() const { return rasterSize_; }
    std::span<const std::uint32_t> pixels() const { return pixels_; }
    PixelSize size() const { return size_; }
    void draw(PaintContext& context, const Rect& destination);
    void releaseTexture() { texture_ = {}; store_ = nullptr; }

private:
    PixelSize size_{}, rasterSize_{};
    std::vector<std::uint32_t> pixels_;
    ImageStore::Image texture_;
    ImageStore* store_ = nullptr;
    bool dirty_ = false;
};

class GLW_EXPORT ImageView : public Widget {
public:
    enum class Fit { Contain, Cover, Stretch, Original };
    ImageView();
    // PNG, JPEG or SVG data. A failed load leaves the current image intact.
    bool setImage(std::string_view bytes);
    bool setPixels(PixelSize size, std::span<const std::uint8_t> pixels);
    const Picture& picture() const { return picture_; }
    void clear();
    PixelSize imageSize() const { return picture_.size(); }
    void setFit(Fit fit);
    Fit fit() const { return fit_; }
    // Position within the available space, from start (0) to end (1).
    void setPosition(float horizontal, float vertical);

protected:
    Size measureContent(Size available) override;
    void paint(PaintContext& context) override;
    void onRootChanged() override { picture_.releaseTexture(); }

private:
    Picture picture_;
    Fit fit_ = Fit::Contain;
    float x_ = 0.5f, y_ = 0.5f;
};

} // namespace glw
