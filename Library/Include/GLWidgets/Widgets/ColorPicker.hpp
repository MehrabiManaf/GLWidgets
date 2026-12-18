// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/Button.hpp>

#include <memory>
#include <string>
#include <string_view>

namespace glw {

// sRGB bytes. Alpha, when enabled, comes last. Parsing also accepts input without '#'.
GLW_EXPORT std::string colorHex(Color color, bool alpha = false);
GLW_EXPORT std::optional<Color> colorFromHex(std::string_view text, bool alpha = false);

// The inline editor reports live changes. The modal version only reports an accepted selection.
GLW_EXPORT std::unique_ptr<Widget> makeColorEditor(Color initial, std::function<void(Color)> changed, bool alpha = false);
GLW_EXPORT bool showColorPicker(Widget& from, Color initial, std::function<void(Color)> accepted, bool alpha = false);

class GLW_EXPORT ColorPicker : public Button {
public:
    struct Props {
        Color color;
        bool alpha = false;
        bool showHex = true;
        std::function<void(Color)> onChanged;
    };

    ColorPicker();
    explicit ColorPicker(Props props);
    Color color() const { return color_; }
    void setColor(Color color); // silent
    void setOnChanged(std::function<void(Color)> changed) { changed_ = std::move(changed); }

protected:
    void paint(PaintContext& context) override;

private:
    Color color_;
    bool alpha_, showHex_;
    std::function<void(Color)> changed_;
    std::shared_ptr<int> lifetime_ = std::make_shared<int>();
};

} // namespace glw
