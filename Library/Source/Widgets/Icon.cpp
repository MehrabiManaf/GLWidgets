// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/Icon.hpp>

#include <GLWidgets/Core/Assert.hpp>
#include <GLWidgets/Core/Error.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Paint/Renderer.hpp>
#include <GLWidgets/Rhi/Device.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

#include <thorvg.h>

namespace glw {

namespace {

// ThorVG started once, for the life of the program, on the calling thread (no threads of its own: icons are small).
void startThorVG() {
    struct Started {
        Started() { tvg::Initializer::init(0); }
        ~Started() { tvg::Initializer::term(); }
    };
    static Started started;
}

} // namespace

struct Icon::Data {
    std::uint64_t id = 0;               // what the atlas knows it by (an address may be another icon's later)
    tvg::Picture* svg = nullptr;        // parsed once, kept (a reference of its own) to be drawn at any size
    float width = 0, height = 0;        // its own size (the viewBox's)
    Painted painted;
    bool monochrome = false;

    ~Data() {
        if (svg)
            svg->unref();
    }
};

namespace {

std::uint64_t nextId() {
    static std::atomic<std::uint64_t> next{1};
    return next++;
}

} // namespace

Icon Icon::fromSvg(std::string_view svg, bool monochrome) {
    startThorVG();
    tvg::Picture* picture = tvg::Picture::gen();
    picture->ref();
    float width = 0, height = 0;
    if (picture->load(svg.data(), static_cast<std::uint32_t>(svg.size()), "svg", nullptr, true) != tvg::Result::Success) {
        picture->unref();
        throw Error("Icon: not an SVG document it can read");
    }
    picture->size(&width, &height);
    if (width <= 0 || height <= 0) {
        picture->unref();
        throw Error("Icon: an SVG document without a size (width, height or viewBox)");
    }
    auto data = std::make_shared<Data>();
    data->id = nextId();
    data->svg = picture;
    data->width = width;
    data->height = height;
    data->monochrome = monochrome;
    Icon icon;
    icon.data_ = std::move(data);
    return icon;
}

Icon Icon::fromSvgFile(const std::string& path, bool monochrome) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        throw Error("Icon: cannot read " + path);
    std::stringstream text;
    text << in.rdbuf();
    return fromSvg(text.str(), monochrome);
}

Icon Icon::fromPainter(Painted paint) {
    auto data = std::make_shared<Data>();
    data->id = nextId();
    data->painted = std::move(paint);
    data->monochrome = true;
    Icon icon;
    icon.data_ = std::move(data);
    return icon;
}

bool Icon::monochrome() const {
    return data_ && data_->monochrome;
}

void Icon::draw(PaintContext& context, const Rect& rect, Color color) const {
    draw(context, rect, color, std::nullopt);
}

void Icon::draw(PaintContext& context, const Rect& rect, Color color, std::optional<Color> background) const {
    if (!data_ || rect.empty())
        return;
    paint::Painter& p = context.painter;
    if (data_->painted) {
        data_->painted(p, rect, color);
        return;
    }
    IconAtlas* atlas = context.ui.icons;
    if (!atlas)
        return;
    // on the target's pixels: its size in pixels is what it is rasterized at
    const paint::Transform& t = p.transform();
    const float ppd = p.pixelsPerDip();
    const Rect target = t.map(rect);
    const int w = std::max(1, static_cast<int>(std::lround(target.width * ppd)));
    const int h = std::max(1, static_cast<int>(std::lround(target.height * ppd)));
    const float x = std::round(target.x * ppd), y = std::round(target.y * ppd);
    const PixelRect image = atlas->image(*this, w, h, background);
    if (image.empty())
        return;
    const PixelSize size = atlas->size();
    const Rect uv{static_cast<float>(image.x) / size.width, static_cast<float>(image.y) / size.height,
                  static_cast<float>(image.width) / size.width, static_cast<float>(image.height) / size.height};
    const Rect local = t.unmap(Rect{x / ppd, y / ppd, w / ppd, h / ppd});
    p.drawImage(local, atlas->texture(), data_->monochrome ? color : Color{1, 1, 1, color.a}, uv);
}

// ---- atlas ----

namespace {

struct Key {
    std::uint64_t icon;
    int width, height;
    std::uint32_t background;
    bool operator==(const Key&) const = default;
};

struct KeyHash {
    std::size_t operator()(const Key& k) const {
        return std::hash<std::uint64_t>()(k.icon) ^ (static_cast<std::size_t>(k.width) << 20) ^ static_cast<std::size_t>(k.height) ^
               (static_cast<std::size_t>(k.background) * 2654435761u);
    }
};

struct Shelf {
    int y = 0;
    int height = 0;
    int x = 0;
};

PixelRect united(const PixelRect& a, const PixelRect& b) {
    if (a.empty())
        return b;
    const int left = std::min(a.x, b.x), top = std::min(a.y, b.y);
    const int right = std::max(a.x + a.width, b.x + b.width), bottom = std::max(a.y + a.height, b.y + b.height);
    return {left, top, right - left, bottom - top};
}

} // namespace

struct IconAtlas::Impl {
    paint::TextureId texture = 0;
    int size = 0;
    std::vector<std::byte> pixels;          // RGBA, premultiplied
    std::unordered_map<Key, PixelRect, KeyHash> images;
    std::vector<Shelf> shelves;
    int nextShelf = 0;
    PixelRect dirty;
    bool cleared = false;
    std::unique_ptr<rhi::Texture> gpu;
    std::vector<std::byte> staging;
    std::unique_ptr<tvg::SwCanvas> canvas;  // ThorVG's CPU rasterizer, aimed at `scratch` each time
    std::vector<std::uint32_t> scratch;

    // A place for a w x h image, a pixel apart from its neighbours; empty when there is no room left.
    PixelRect allocate(int w, int h) {
        const int pw = w + 1, ph = h + 1;
        for (Shelf& shelf : shelves) {
            if (shelf.height >= ph && shelf.height <= ph + ph / 2 + 2 && shelf.x + pw <= size) {
                const PixelRect r{shelf.x, shelf.y, w, h};
                shelf.x += pw;
                return r;
            }
        }
        if (nextShelf + ph > size || pw > size)
            return {};
        shelves.push_back(Shelf{nextShelf, ph, pw});
        const PixelRect r{0, nextShelf, w, h};
        nextShelf += ph;
        return r;
    }

    void clear() {
        std::fill(pixels.begin(), pixels.end(), std::byte{0});
        images.clear();
        shelves.clear();
        nextShelf = 0;
        dirty = {0, 0, size, size};
        cleared = true;
    }
};

IconAtlas::IconAtlas(paint::TextureId texture, int size) : impl_(std::make_unique<Impl>()) {
    GLW_EXPECTS(size > 0);
    impl_->texture = texture;
    impl_->size = size;
    impl_->pixels.assign(static_cast<std::size_t>(size) * size * 4, std::byte{0});
    impl_->dirty = {0, 0, size, size};
}

IconAtlas::~IconAtlas() = default;

namespace {

constexpr unsigned edgeCoverage = 96;

Color svgInk(std::uint32_t pixel) {
    const float scale = 1.0f / static_cast<float>(pixel >> 24);
    return {std::min(1.0f, (pixel & 255) * scale), std::min(1.0f, ((pixel >> 8) & 255) * scale),
            std::min(1.0f, ((pixel >> 16) & 255) * scale)};
}

struct ArtworkTone {
    float scale = 1;
    float offset = 0;
};

ArtworkTone artworkTone(const std::vector<std::uint32_t>& pixels, int width, int height, Color background) {
    std::vector<float> silhouette;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto i = static_cast<std::size_t>(y) * width + x;
            if ((pixels[i] >> 24) < edgeCoverage)
                continue;
            if (x == 0 || x + 1 == width || y == 0 || y + 1 == height ||
                (pixels[i - 1] >> 24) < edgeCoverage || (pixels[i + 1] >> 24) < edgeCoverage ||
                (pixels[i - width] >> 24) < edgeCoverage || (pixels[i + width] >> 24) < edgeCoverage)
                silhouette.push_back(relativeLuminance(svgInk(pixels[i])));
        }
    }
    if (silhouette.empty())
        return {};
    const float surface = relativeLuminance(background) + 0.05f;
    const auto score = [&](ArtworkTone tone) {
        float total = 0;
        for (float light : silhouette) {
            const float ink = tone.scale * light + tone.offset + 0.05f;
            total += std::min(3.0f, std::max(ink, surface) / std::min(ink, surface));
        }
        return total / static_cast<float>(silhouette.size());
    };
    ArtworkTone best;
    float readable = score(best);
    const float maxShade = readable < 1.65f ? 0.30f : 0.18f;
    // One affine transform in linear light preserves luminance order and hue.
    // The small search is only done when rasterizing a new atlas variant.
    for (int step = 1; step <= 4 && readable < 2.7f; ++step) {
        const float amount = step / 4.0f;
        const float lift = amount * 0.065f;
        for (const ArtworkTone tone : {ArtworkTone{1 - maxShade * amount, 0}, ArtworkTone{1 - lift, lift}}) {
            const float candidate = score(tone);
            if (candidate > readable + 0.02f) {
                best = tone;
                readable = candidate;
            }
        }
    }
    return best;
}

void adaptArtwork(std::vector<std::uint32_t>& pixels, int width, int height, Color background) {
    const ArtworkTone tone = artworkTone(pixels, width, height, background);
    if (tone.scale == 1)
        return;

    std::unordered_map<std::uint32_t, std::uint32_t> shades;
    for (auto& pixel : pixels) {
        const auto alpha = pixel >> 24;
        if (!alpha)
            continue;
        auto [it, fresh] = shades.try_emplace(pixel);
        if (fresh) {
            const auto channel = [tone, alpha](float s) {
                const float linear = s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
                const float adjusted = tone.scale * linear + tone.offset;
                const float encoded = adjusted <= 0.0031308f ? adjusted * 12.92f : 1.055f * std::pow(adjusted, 1 / 2.4f) - 0.055f;
                return static_cast<std::uint32_t>(std::lround(encoded * alpha));
            };
            const Color ink = svgInk(pixel);
            it->second = (alpha << 24) | (channel(ink.b) << 16) | (channel(ink.g) << 8) | channel(ink.r);
        }
        pixel = it->second;
    }
}

} // namespace

PixelRect IconAtlas::image(const Icon& icon, int width, int height) {
    return image(icon, width, height, std::nullopt);
}

PixelRect IconAtlas::image(const Icon& icon, int width, int height, std::optional<Color> background) {
    Impl& d = *impl_;
    if (!icon.data_ || !icon.data_->svg || width <= 0 || height <= 0 || width > d.size || height > d.size)
        return {};
    const auto byte = [](float c) { return static_cast<std::uint32_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255)); };
    const bool adapt = background.has_value() && !icon.monochrome();
    const auto surface = adapt ? 0x1000000u | byte(background->r) << 16 | byte(background->g) << 8 | byte(background->b) : 0u;
    const Key key{icon.data_->id, width, height, surface};
    if (const auto it = d.images.find(key); it != d.images.end())
        return it->second;
    PixelRect rect = d.allocate(width, height);
    if (rect.empty()) {
        d.clear();
        rect = d.allocate(width, height);
        if (rect.empty())
            return {};
    }
    // rasterized to fit, in the middle: premultiplied RGBA in memory, as ThorVG's ABGR8888 is on a little-endian machine
    // (a monochrome one made coverage only: white, as much as it covers)
    if (!d.canvas)
        d.canvas.reset(tvg::SwCanvas::gen());
    const Icon::Data& data = *icon.data_;
    const float scale = std::min(width / data.width, height / data.height);
    d.scratch.assign(static_cast<std::size_t>(width) * height, 0);
    d.canvas->target(d.scratch.data(), static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(width),
                     static_cast<std::uint32_t>(height), tvg::ColorSpace::ABGR8888);
    data.svg->size(data.width * scale, data.height * scale);
    data.svg->translate((width - data.width * scale) / 2, (height - data.height * scale) / 2);
    d.canvas->add(data.svg);
    d.canvas->draw(true);
    d.canvas->sync();
    d.canvas->remove(data.svg);         // the icon's reference keeps it
    const bool mono = data.monochrome;
    if (adapt)
        adaptArtwork(d.scratch, width, height, *background);
    for (int row = 0; row < height; ++row) {
        const std::uint32_t* source = &d.scratch[static_cast<std::size_t>(row) * width];
        std::byte* target = &d.pixels[(static_cast<std::size_t>(rect.y + row) * d.size + rect.x) * 4];
        for (int x = 0; x < width; ++x) {
            const std::uint32_t p = source[x];
            const auto a = static_cast<std::byte>(p >> 24);
            target[x * 4 + 0] = mono ? a : static_cast<std::byte>(p & 0xff);
            target[x * 4 + 1] = mono ? a : static_cast<std::byte>((p >> 8) & 0xff);
            target[x * 4 + 2] = mono ? a : static_cast<std::byte>((p >> 16) & 0xff);
            target[x * 4 + 3] = a;
        }
    }
    d.dirty = united(d.dirty, rect);
    d.images.emplace(key, rect);
    return rect;
}

paint::TextureId IconAtlas::texture() const {
    return impl_->texture;
}

PixelSize IconAtlas::size() const {
    return {impl_->size, impl_->size};
}

bool IconAtlas::upload(rhi::Device& device, rhi::CommandList& commands, paint::Renderer& renderer) {
    Impl& d = *impl_;
    if (!d.gpu) {
        d.gpu = device.createTexture({{d.size, d.size}, rhi::TextureFormat::RGBA8, rhi::TextureUsage::Sampled});
        renderer.setTexture(d.texture, d.gpu.get());
        d.dirty = {0, 0, d.size, d.size};
    }
    if (!d.dirty.empty()) {
        const PixelRect& r = d.dirty;
        d.staging.resize(static_cast<std::size_t>(r.width) * r.height * 4);
        for (int row = 0; row < r.height; ++row) {
            std::memcpy(&d.staging[static_cast<std::size_t>(row) * r.width * 4],
                        &d.pixels[(static_cast<std::size_t>(r.y + row) * d.size + r.x) * 4], static_cast<std::size_t>(r.width) * 4);
        }
        commands.upload(*d.gpu, r, d.staging);
    }
    clearDirty();
    return std::exchange(d.cleared, false);
}

std::span<const std::byte> IconAtlas::pixels() const {
    return impl_->pixels;
}

PixelRect IconAtlas::dirty() const {
    return impl_->dirty;
}

void IconAtlas::clearDirty() {
    impl_->dirty = {};
}

} // namespace glw
