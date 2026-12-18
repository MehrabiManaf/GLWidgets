// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/ImageStore.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/SpinBox.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>

namespace glw {
namespace {
constexpr float pi = std::numbers::pi_v<float>;
float unit(float v) { return std::clamp(v, 0.f, 1.f); }
constexpr Color white{1, 1, 1}, black{0, 0, 0};

struct Hsv {
    float h = 0, s = 0, v = 0;

    void read(Color c) {
        v = std::max({c.r, c.g, c.b});
        const float d = v - std::min({c.r, c.g, c.b});
        // Remember the chosen hue through grey, and saturation through black.
        if (v > 0) s = d / v;
        if (d == 0) return;
        if (v == c.r) h = (c.g - c.b) / d;
        else if (v == c.g) h = 2 + (c.b - c.r) / d;
        else h = 4 + (c.r - c.g) / d;
        h = (h < 0 ? h + 6 : h) / 6;
    }

    Color rgb(float alpha = 1) const {
        auto channel = [&](float n) {
            const float k = std::fmod(n + 6 * h, 6.f);
            return v * (1 - s * unit(std::min(k, 4 - k)));
        };
        return {channel(5), channel(3), channel(1), alpha};
    }
};

float hue(float x, float y) {
    const float a = std::atan2(-y, x) / (2 * pi);
    return a < 0 ? a + 1 : a;
}

void swatch(paint::Painter& p, Rect rect, Color c) {
    if (c.a < 1) {
        for (int y = 0; y < rect.height; y += 6)
            for (int x = 0; x < rect.width; x += 6) {
                const float value = ((x + y) / 6) % 2 ? .56f : .85f;
                p.fillRect({rect.x + x, rect.y + y, std::min(6.f, rect.width - x),
                            std::min(6.f, rect.height - y)}, {value, value, value});
            }
    }
    p.fillRoundedRect(rect, c.a < 1 ? 0.f : 4.f, c);
}

class HexField final : public LineEdit {
public:
    std::function<void()> normalize;
    bool valid = true;
private:
    void onKey(KeyEvent& event) override {
        if (!valid && event.pressed && event.key == platform::Key::Enter) {
            selectAll();
            event.handled = true;
        } else LineEdit::onKey(event);
    }
    void paint(PaintContext& ctx) override {
        LineEdit::paint(ctx);
        if (!valid) ctx.painter.strokeRoundedRect({1, 1, size().width - 2, size().height - 2},
            style().cornerRadius, 2, ctx.ui.theme.textEdit.error);
    }
    void onFocusChanged(bool focused) override {
        LineEdit::onFocusChanged(focused);
        if (!focused) normalize();
    }
};

class ColorEditor final : public Widget {
public:
    ColorEditor(Color initial, std::function<void(Color)> changed, bool alpha)
        : original_(alpha ? initial : withAlpha(initial, 1)), color_(original_), changed_(std::move(changed)), alpha_(alpha) {
        hsv_.read(color_);
        auto label = [&](LocalizedText text) {
            return &add(std::make_unique<Label>(Label::Props{.text = std::move(text), .fontSize = 12, .muted = true}));
        };
        oldLabel_ = label(tr("Original"));
        newLabel_ = label(tr("New"));
        hexLabel_ = label("Hex");
        hex_ = &add(std::make_unique<HexField>());
        hex_->setAccepts([alpha](std::string_view value) {
            if (value.starts_with('#')) value.remove_prefix(1);
            return value.size() <= (alpha ? 8u : 6u) && value.find_first_not_of("0123456789abcdefABCDEF") == value.npos;
        });
        hex_->normalize = [this] {
            hex_->valid = true;
            hex_->setText(colorHex(color_, alpha_));
        };
        hex_->setOnChanged([this](const auto& value) {
            const auto c = colorFromHex(value, alpha_);
            hex_->valid = c.has_value();
            if (c) {
                hsv_.read(*c);
                update(*c, true);
            }
        });
        constexpr const char* names[] = {"R", "G", "B", "H", "S", "V", "A"};
        for (int i = 0; i < count(); ++i) {
            labels_[i] = label(names[i]);
            fields_[i] = &add(std::make_unique<SpinBox>(SpinBox::Props{
                .minimum = 0, .maximum = limits[i],
                .onChanged = [this, i](double v) { setChannel(i, static_cast<float>(v / limits[i])); }, .buttons = false}));
        }
        update(color_);
    }

private:
    static constexpr double limits[] = {255, 255, 255, 360, 100, 100, 255};
    int count() const { return alpha_ ? 7 : 6; }
    std::array<float, 7> values() const {
        return {color_.r, color_.g, color_.b, hsv_.h, hsv_.s, hsv_.v, color_.a};
    }
    void update(Color c, bool typing = false) {
        const bool different = color_ != c;
        color_ = c;
        if (!typing) hex_->normalize();
        auto channels = values();
        for (int i = 0; i < count(); ++i) fields_[i]->setValue(std::round(channels[i] * limits[i]));
        dirty_ = true;
        invalidatePaint();
        if (different && changed_) changed_(color_);
    }

    Color sample(int i, float v) const {
        switch (i) {
        case 0: return {v, color_.g, color_.b};
        case 1: return {color_.r, v, color_.b};
        case 2: return {color_.r, color_.g, v};
        case 3: return Hsv{v, 1, 1}.rgb();
        case 4: return Hsv{hsv_.h, v, hsv_.v}.rgb();
        case 5: return Hsv{hsv_.h, hsv_.s, v}.rgb();
        default: return withAlpha(color_, v);
        }
    }
    void setChannel(int i, float v) {
        if (i < 3) {
            Color c = withAlpha(sample(i, v), color_.a);
            hsv_.read(c);
            update(c);
        } else if (i == 6) update(withAlpha(color_, v));
        else {
            if (i == 3) hsv_.h = v;
            if (i == 4) hsv_.s = v;
            if (i == 5) hsv_.v = v;
            update(hsv_.rgb(color_.a));
        }
    }

    Size measureContent(Size available) override {
        Widget::measureContent(available);
        return {414, alpha_ ? 382.f : 344.f};
    }
    void arrangeContent(const Rect& r) override {
        const float diameter = std::min(202.f, r.width * .49f);
        wheelRect_ = {r.x + 3, r.y + 5, diameter, diameter};
        valueRect_ = {wheelRect_.right() + 16, r.y + 6, 18, diameter - 2};
        const float x = valueRect_.right() + 20, w = std::max(0.f, r.right() - x - 2);
        const float half = (w - 4) / 2;
        oldLabel_->arrange({x, r.y, half, 20});
        newLabel_->arrange({x + half + 4, r.y, half, 20});
        old_ = {x, r.y + 24, half, 54};
        current_ = {x + half + 4, old_.y, half, old_.height};
        hexLabel_->arrange({x, r.y + 89, 25, 32});
        hex_->arrange({x + 31, r.y + 89, w - 31, 32});
        const float step = (w + 5) / 6;
        for (int i = 0; i < 12; ++i)
            chips_[i] = {x + step * (i % 6), r.y + 145 + (i / 6) * 32.f, step - 5, 26};
        const float col = (r.width - 24) / 2;
        for (int i = 0; i < count(); ++i) {
            const float left = r.x + (i >= 3 && i < 6 ? col + 24 : 0);
            const float top = r.y + 230 + (i == 6 ? 3 : i % 3) * 38.f;
            const float end = left + (i == 6 ? r.width : col);
            labels_[i]->arrange({left, top, 16, 32});
            tracks_[i] = {left + 20, top + 10, end - left - 88, 12};
            fields_[i]->arrange({end - 56, top, 56, 32});
        }
    }

    void onRootChanged() override {
        wheel_ = {};
        gradients_ = {};
        dirty_ = true;
    }

    void prepare(ImageStore& images) {
        if (!wheel_) {
            wheel_ = images.make();
            constexpr int side = 384;
            wheel_.resize({side, side});
            for (int y = 0; y < side; ++y) {
                auto row = wheel_.row(y);
                for (int x = 0; x < side; ++x) {
                    const float u = x + .5f - side / 2, v = y + .5f - side / 2;
                    const float radius = std::sqrt(u * u + v * v);
                    const float a = unit((side / 2 - radius) * .5f);
                    row[x] = a == 0 ? 0 : ImageStore::pixel(Hsv{hue(u, v), unit(radius / (side / 2)), 1}.rgb(a));
                }
            }
            wheel_.changed();
            gradients_ = images.make();
            gradients_.resize({256, 7});
        }
        if (!dirty_) return;
        for (int i = 0; i < count(); ++i) {
            auto row = gradients_.row(i);
            for (int x = 0; x < 256; ++x) row[x] = ImageStore::pixel(sample(i, x / 255.f));
        }
        gradients_.changed();
        dirty_ = false;
    }

    Color chip(int i) const {
        if (i == 10) return white;
        if (i == 11) return black;
        return context()->theme.chart.series[i];
    }
    void paint(PaintContext& ctx) override {
        auto& p = ctx.painter;
        const auto border = ctx.ui.theme.palette.border;
        if (ctx.ui.images) prepare(*ctx.ui.images);
        if (wheel_) p.drawImage(wheelRect_, wheel_.texture());
        const float d = hsv_.s * wheelRect_.width / 2;
        auto cursor = wheelRect_.center();
        cursor.x += d * std::cos(2 * pi * hsv_.h);
        cursor.y -= d * std::sin(2 * pi * hsv_.h);
        p.strokeCircle(cursor, 6, 4, black);
        p.strokeCircle(cursor, 6, 2, white);
        p.fillRoundedRect(valueRect_, 4, sample(5, 1), black);
        const Rect thumb{valueRect_.x - 3, valueRect_.bottom() - valueRect_.height * hsv_.v - 3, valueRect_.width + 6, 6};
        p.strokeRoundedRect(thumb, 2, 4, black);
        p.strokeRoundedRect(thumb, 2, 2, white);
        swatch(p, old_, original_);
        swatch(p, current_, color_);
        for (int i = 0; i < 12; ++i) {
            swatch(p, chips_[i], chip(i));
            p.strokeRoundedRect(chips_[i], 4, 1, border);
        }
        p.drawLine({0, 218}, {size().width, 218}, 1, border);
        const auto channels = values();
        for (int i = 0; i < count(); ++i) {
            const auto r = tracks_[i];
            if (i == 6) swatch(p, r, {0, 0, 0, 0});
            if (gradients_) p.drawImage(r, gradients_.texture(), white, {0, (i + .5f) / 7, 1, 0});
            const Point at{r.x + channels[i] * r.width, r.center().y};
            p.fillCircle(at, 8, black);
            p.fillCircle(at, 7, white);
            p.fillCircle(at, 5, sample(i, channels[i]));
        }
    }
    void onMouse(MouseEvent& e) override {
        const auto pt = e.position;
        const float dx = pt.x - wheelRect_.center().x, dy = pt.y - wheelRect_.center().y;
        const float radius = std::sqrt(dx * dx + dy * dy);
        if (e.type == MouseEventType::Press && e.button == platform::MouseButton::Left) {
            drag_ = -1;
            if (radius <= wheelRect_.width / 2 + 5) drag_ = 7;
            else if (valueRect_.inflated(5).contains(pt)) drag_ = 8;
            else if (old_.contains(pt)) {
                hsv_.read(original_);
                update(original_);
                e.handled = true;
                return;
            } else {
                for (int i = 0; i < 12; ++i) {
                    if (!chips_[i].contains(pt)) continue;
                    const auto c = withAlpha(chip(i), color_.a);
                    hsv_.read(c);
                    update(c);
                    e.handled = true;
                    return;
                }
                for (int i = 0; i < count(); ++i)
                    if (tracks_[i].inflated(7).contains(pt)) drag_ = i;
            }
        } else if (e.type == MouseEventType::Release && e.button == platform::MouseButton::Left) {
            e.handled = drag_ != -1;
            drag_ = -1;
            return;
        } else if (e.type != MouseEventType::Move) return;
        if (drag_ == -1) return;
        e.handled = true;
        if (drag_ == 7) {
            if (radius > 0) hsv_.h = hue(dx, dy);
            if (hsv_.v == 0) hsv_.v = 1; // picking from black should give immediate visual feedback
            hsv_.s = unit(radius * 2 / wheelRect_.width);
            update(hsv_.rgb(color_.a));
        } else if (drag_ == 8) setChannel(5, unit((valueRect_.bottom() - pt.y) / valueRect_.height));
        else setChannel(drag_, unit((pt.x - tracks_[drag_].x) / tracks_[drag_].width));
    }

    Color original_, color_;
    Hsv hsv_;
    std::function<void(Color)> changed_;
    bool alpha_, dirty_ = true;
    int drag_ = -1;
    HexField* hex_;
    Label *oldLabel_, *newLabel_, *hexLabel_;
    std::array<Label*, 7> labels_{};
    std::array<SpinBox*, 7> fields_{};
    ImageStore::Image wheel_, gradients_;
    Rect wheelRect_, valueRect_, old_, current_;
    std::array<Rect, 12> chips_;
    std::array<Rect, 7> tracks_;
};
} // namespace

std::string colorHex(Color color, bool alpha) {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string text = "#";
    for (const float c : {color.r, color.g, color.b, color.a}) {
        const auto byte = std::lround(unit(c) * 255);
        text.push_back(digits[byte >> 4]);
        text.push_back(digits[byte & 15]);
        if (!alpha && text.size() == 7) break;
    }
    return text;
}

std::optional<Color> colorFromHex(std::string_view text, bool alpha) {
    if (text.starts_with('#')) text.remove_prefix(1);
    if (text.size() != 6 && !(alpha && text.size() == 8)) return {};
    unsigned value = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value, 16);
    if (result.ec != std::errc{} || result.ptr != end) return {};
    if (text.size() == 6) value = (value << 8) | 255;
    return Color{(value >> 24) / 255.f, ((value >> 16) & 255) / 255.f, ((value >> 8) & 255) / 255.f, (value & 255) / 255.f};
}

std::unique_ptr<Widget> makeColorEditor(Color initial, std::function<void(Color)> changed, bool alpha) {
    return std::make_unique<ColorEditor>(initial, std::move(changed), alpha);
}

bool showColorPicker(Widget& from, Color initial, std::function<void(Color)> accepted, bool alpha) {
    auto draft = std::make_shared<Color>(alpha ? initial : withAlpha(initial, 1));
    return showDialog(from, {.title = tr("Color Picker"),
        .content = makeColorEditor(*draft, [draft](Color c) { *draft = c; }, alpha),
        .buttons = {tr("Apply"), tr("Cancel")},
        .onClosed = [draft, accepted = std::move(accepted)](auto button) {
            if (button == 0u && accepted) accepted(*draft);
        }});
}

ColorPicker::ColorPicker() : ColorPicker(Props{}) {}
ColorPicker::ColorPicker(Props props)
    : alpha_(props.alpha), showHex_(props.showHex), changed_(std::move(props.onChanged)) {
    setAlignment(Alignment::Stretch, Alignment::Center);
    setMinimumSize({showHex_ ? 100.f : 28.f, 30});
    setColor(props.color);
    setOnClick([this] {
        showColorPicker(*this, color_, [this, weak = std::weak_ptr(lifetime_)](Color c) {
            if (weak.expired() || colorHex(color_, alpha_) == colorHex(c, alpha_)) return;
            setColor(c);
            if (auto changed = changed_) changed(c);
        }, alpha_);
    });
}

void ColorPicker::setColor(Color color) {
    color_ = alpha_ ? color : withAlpha(color, 1);
    if (showHex_) setText(colorHex(color_, alpha_));
    invalidatePaint();
}

void ColorPicker::paint(PaintContext& ctx) {
    const Rect r{2, 2, size().width - 4, size().height - 4};
    swatch(ctx.painter, r, color_);
    const auto& palette = ctx.ui.theme.palette;
    const bool active = hasFocus() || hovered();
    ctx.painter.strokeRoundedRect(r, 4, active ? 2.f : 1.f, active ? palette.accent : palette.border);
    label().setColor(relativeLuminance(color_) > .18f || color_.a < .5f ? black : white);
}

} // namespace glw
