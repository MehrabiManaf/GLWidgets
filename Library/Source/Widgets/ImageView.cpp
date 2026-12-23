// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include "ThorVG.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace glw {

ImageView::ImageView() {
    // Stacks can shrink the view below the source resolution.
    setStretch(1);
    setSizePolicy(SizePolicy::Expanding, SizePolicy::Expanding);
}

bool Picture::load(std::string_view bytes) {
    if (bytes.empty() || bytes.size() > 32u * 1024 * 1024) return false;
    const char* format = bytes.starts_with("\x89PNG\r\n\x1a\n") ? "png" : bytes.starts_with("\xff\xd8") ? "jpg" : "svg";
    detail::startThorVG();
    auto release = [](tvg::Picture* p) { p->unref(); };
    std::unique_ptr<tvg::Picture, decltype(release)> picture(tvg::Picture::gen(), release);
    picture->ref();
    if (picture->load(bytes.data(), static_cast<std::uint32_t>(bytes.size()), format, nullptr, true) != tvg::Result::Success)
        return false;
    float w = 0, h = 0;
    if (picture->size(&w, &h) != tvg::Result::Success || !(w > 0 && h > 0 && w <= 8192 && h <= 8192)) return false;
    // Small SVG artwork should remain sharp when scaled up on a high-DPI screen.
    // Keep its logical dimensions separate from the cached texture.
    const float scale = format[0] == 's' && std::max(w, h) < 512 ? 512 / std::max(w, h) : 1;
    if (!std::isfinite(scale)) return false;
    if (scale > 1 && picture->size(w * scale, h * scale) != tvg::Result::Success) return false;
    const auto width = static_cast<int>(std::ceil(w * scale)), height = static_cast<int>(std::ceil(h * scale));
    if (width * height > 32 * 1024 * 1024) return false;
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * height);
    std::unique_ptr<tvg::SwCanvas> canvas(tvg::SwCanvas::gen());
    if (canvas->target(pixels.data(), width, width, height, tvg::ColorSpace::ABGR8888) != tvg::Result::Success ||
        canvas->add(picture.get()) != tvg::Result::Success || canvas->draw(true) != tvg::Result::Success ||
        canvas->sync() != tvg::Result::Success) return false;
    releaseTexture();
    size_ = {static_cast<int>(std::ceil(w)), static_cast<int>(std::ceil(h))};
    rasterSize_ = {width, height};
    pixels_ = std::move(pixels);
    return true;
}

bool Picture::setPixels(PixelSize size, std::span<const std::uint8_t> pixels) {
    if (size.empty() || size.width > 8192 || size.height > 8192) return false;
    const auto count = std::size_t(size.width) * size.height;
    if (count > 32 * 1024 * 1024 || pixels.size() != count * 4) return false;
    pixels_.resize(count);
    std::memcpy(pixels_.data(), pixels.data(), pixels.size());
    size_ = rasterSize_ = size;
    dirty_ = true;
    return true;
}

void Picture::draw(PaintContext& context, const Rect& destination) {
    if (pixels_.empty() || !context.ui.images || destination.width <= 0 || destination.height <= 0) return;
    if (store_ != context.ui.images) releaseTexture();
    if (!texture_) {
        store_ = context.ui.images;
        texture_ = store_->make();
        dirty_ = true;
    }
    if (dirty_) {
        texture_.resize(rasterSize_);
        for (int y = 0; y < rasterSize_.height; ++y)
            std::copy_n(pixels_.data() + static_cast<std::size_t>(y) * rasterSize_.width, rasterSize_.width, texture_.row(y).data());
        texture_.changed();
        dirty_ = false;
    }
    context.painter.drawImage(destination, texture_.texture());
}

bool ImageView::setImage(std::string_view bytes) {
    const auto previous = imageSize();
    if (!picture_.load(bytes)) return false;
    if (imageSize() == previous) invalidatePaint();
    else invalidateLayout();
    return true;
}

bool ImageView::setPixels(PixelSize size, std::span<const std::uint8_t> pixels) {
    const auto previous = imageSize();
    if (!picture_.setPixels(size, pixels)) return false;
    if (imageSize() == previous) invalidatePaint();
    else invalidateLayout();
    return true;
}

void ImageView::clear() {
    if (imageSize().empty()) return;
    picture_ = {};
    invalidateLayout();
}

void ImageView::setFit(Fit fit) {
    if (fit_ == fit) return;
    fit_ = fit;
    invalidatePaint();
}

void ImageView::setPosition(float horizontal, float vertical) {
    x_ = std::clamp(horizontal, 0.0f, 1.0f);
    y_ = std::clamp(vertical, 0.0f, 1.0f);
    invalidatePaint();
}

Size ImageView::measureContent(Size) {
    return imageSize().empty() ? Size{160, 100} : Size{float(imageSize().width), float(imageSize().height)};
}

void ImageView::paint(PaintContext& context) {
    const Rect area = contentRect();
    if (imageSize().empty() || area.width <= 0 || area.height <= 0) return;
    Rect dest = area;
    if (fit_ != Fit::Stretch) {
        const float xScale = area.width / imageSize().width, yScale = area.height / imageSize().height;
        const float scale = fit_ == Fit::Original ? 1 : fit_ == Fit::Cover ? std::max(xScale, yScale) : std::min(xScale, yScale);
        dest.width = imageSize().width * scale;
        dest.height = imageSize().height * scale;
        dest.x += (area.width - dest.width) * (rightToLeft() ? 1 - x_ : x_);
        dest.y += (area.height - dest.height) * y_;
    }
    context.painter.pushClip(area);
    picture_.draw(context, dest);
    context.painter.popClip();
}

} // namespace glw
