// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
#include <GLWidgets/Widgets/CheckBox.hpp>
#include <memory>
#include <vector>

namespace glw {

class RadioButton;

// A group can cross widget containers. Its buttons own the group, never the reverse.
class RadioGroup {
public:
    RadioGroup() = default;
    RadioGroup(const RadioGroup&) = delete;
    RadioGroup& operator=(const RadioGroup&) = delete;

private:
    friend class RadioButton;
    std::vector<RadioButton*> buttons_;
};

class GLW_EXPORT RadioButton : public CheckBox {
public:
    struct Props {
        LocalizedText text;
        bool checked = false;
        std::shared_ptr<RadioGroup> group;
        std::function<void()> onSelected;
    };

    RadioButton();
    explicit RadioButton(Props props);
    ~RadioButton() override;
    void setGroup(std::shared_ptr<RadioGroup> group);
    void setChecked(bool checked) override;
    // Selecting a checked option again has no effect.
    void toggle() override;
    void setOnSelected(std::function<void()> handler) { onSelected_ = std::move(handler); }

protected:
    void onKey(KeyEvent& event) override;
    bool radioIndicator() const override { return true; }

private:
    void uncheckOthers();
    std::shared_ptr<RadioGroup> group_;
    std::function<void()> onSelected_;
};

} // namespace glw
