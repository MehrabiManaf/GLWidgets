// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include <GLWidgets/Widgets/RadioButton.hpp>

#include <algorithm>
#include <utility>

namespace glw {

RadioButton::RadioButton() : RadioButton(Props{}) {}

RadioButton::RadioButton(Props props)
    : CheckBox(CheckBox::Props{.text = std::move(props.text), .checked = props.checked}),
      onSelected_(std::move(props.onSelected)) {
    setGroup(std::move(props.group));
}

RadioButton::~RadioButton() {
    if (group_) std::erase(group_->buttons_, this);
}

void RadioButton::setGroup(std::shared_ptr<RadioGroup> group) {
    if (group_ == group) return;
    if (group_) std::erase(group_->buttons_, this);
    group_ = std::move(group);
    if (group_) group_->buttons_.push_back(this);
    if (checked()) uncheckOthers();
}

void RadioButton::uncheckOthers() {
    if (group_) {
        for (auto* button : group_->buttons_)
            if (button != this) button->setChecked(false);
    } else if (parent()) {
        for (const auto& child : parent()->children())
            if (auto* button = dynamic_cast<RadioButton*>(child.get()); button && button != this && !button->group_)
                button->setChecked(false);
    }
}

void RadioButton::setChecked(bool value) {
    if (value) uncheckOthers();
    CheckBox::setChecked(value);
}

void RadioButton::toggle() {
    if (checked() || !enabledInTree()) return;
    CheckBox::toggle();
    if (const auto handler = onSelected_) handler();
}

void RadioButton::onKey(KeyEvent& event) {
    using platform::Key;
    if (!event.pressed || !enabledInTree()) return;
    int direction = 0;
    switch (event.key) {
    case Key::Up: direction = -1; break;
    case Key::Down: direction = 1; break;
    case Key::Left: direction = rightToLeft() ? 1 : -1; break;
    case Key::Right: direction = rightToLeft() ? -1 : 1; break;
    default: return CheckBox::onKey(event);
    }
    std::vector<RadioButton*> siblings;
    if (!group_ && parent()) {
        for (const auto& child : parent()->children())
            if (auto* button = dynamic_cast<RadioButton*>(child.get()); button && !button->group_) siblings.push_back(button);
    }
    const auto& options = group_ ? group_->buttons_ : siblings;
    auto index = std::size_t(std::ranges::find(options, this) - options.begin());
    for (std::size_t i = 1; i < options.size(); ++i) {
        index = (index + (direction > 0 ? 1 : options.size() - 1)) % options.size();
        auto* next = options[index];
        if (!next->enabledInTree() || !next->visibleInTree()) continue;
        event.handled = true;
        next->focus();
        next->toggle();
        return;
    }
}

} // namespace glw
