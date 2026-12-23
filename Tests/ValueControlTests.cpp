// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#include "Check.hpp"
#include "TestUi.hpp"
#include <GLWidgets/Widgets/ImageView.hpp>
#include <GLWidgets/Widgets/ColorPicker.hpp>
#include <GLWidgets/Widgets/Dialog.hpp>
#include <GLWidgets/Widgets/LineEdit.hpp>
#include <GLWidgets/Widgets/ProgressBar.hpp>
#include <GLWidgets/Widgets/RadioButton.hpp>
#include <GLWidgets/Widgets/Slider.hpp>
#include <limits>

using namespace glw;

TEST(aProgressBarClampsItsRangeAndAvoidsRedundantRepaints) {
    UiRoot root{tests::testContext()};
    auto bar = std::make_unique<ProgressBar>(ProgressBar::Props{.minimum = -5, .maximum = 5});
    auto& view = *bar;
    root.setContent(std::move(bar));
    root.setSize({260, 30});
    paint::DrawList draw;
    root.paint(draw);
    CHECK(view.fraction() == 0.5 && !root.needsPaint());
    view.setValue(0);
    CHECK(!root.needsPaint());
    view.setValue(6);
    CHECK(view.value() == 5 && view.fraction() == 1 && root.needsPaint());
    view.setRange(10, 10);
    CHECK(view.value() == 10 && view.fraction() == 0);
    view.setRange(100, 50);
    CHECK(view.minimum() == 50 && view.maximum() == 100 && view.value() == 50);
    view.setValue(std::numeric_limits<double>::quiet_NaN());
    CHECK(view.value() == 50);
}

TEST(aSliderReportsOnlyUserChangesAndSupportsKeyboardAndVerticalDragging) {
    UiRoot root{tests::testContext()};
    std::vector<double> changes;
    auto slider = std::make_unique<Slider>(Slider::Props{.minimum = 10, .maximum = 30, .step = 3,
        .onChanged = [&](double value) { changes.push_back(value); }});
    auto& view = *slider;
    root.setSize({216, 26});
    root.setContent(std::move(slider));
    root.layout();
    view.setValue(12);
    CHECK(changes.empty());
    const auto click = [&](bool down, Point at) {
        root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, down, 1, at});
    };
    click(true, {108, 13});
    CHECK(view.value() == 19 && changes.size() == 1);
    root.dispatch(platform::MouseMoved{1, {107, 13}});
    CHECK(changes.size() == 1);
    root.dispatch(platform::MouseMoved{1, {230, 13}});
    click(false, {230, 13});
    CHECK(view.value() == 30 && changes.size() == 2);
    root.dispatch(platform::KeyChanged{1, platform::Key::Left, {}, true, false});
    CHECK(view.value() == 28 && changes.size() == 3);
    root.dispatch(platform::KeyChanged{1, platform::Key::Home, {}, true, false});
    root.dispatch(platform::KeyChanged{1, platform::Key::Right, {}, true, false});
    CHECK(view.value() == 13 && changes.size() == 5);
    view.setOrientation(Orientation::Vertical);
    root.setSize({26, 216});
    root.layout();
    view.setStep(0);
    click(true, {13, 58});
    click(false, {13, 58});
    CHECK(view.value() == 25 && changes.size() == 6);
    view.setEnabled(false);
    click(true, {13, 100});
    click(false, {13, 100});
    CHECK(view.value() == 25 && changes.size() == 6);
}

TEST(radioGroupsSelectOneOptionAndSkipDisabledButtons) {
    UiRoot root{tests::testContext()};
    auto content = std::make_unique<Widget>();
    auto group = std::make_shared<RadioGroup>();
    int selected = 0;
    auto& first = content->add(std::make_unique<RadioButton>(RadioButton::Props{.text = "First", .checked = true, .group = group}));
    auto& second = content->add(std::make_unique<RadioButton>(RadioButton::Props{.text = "Second", .group = group}));
    auto& third = content->add(std::make_unique<RadioButton>(RadioButton::Props{.text = "Third", .group = group,
        .onSelected = [&] { ++selected; }}));
    second.setEnabled(false);
    root.setContent(std::move(content));
    root.setFocus(&first);
    root.dispatch(platform::KeyChanged{1, platform::Key::Down, {}, true, false});
    CHECK(!first.checked() && third.checked() && third.hasFocus() && selected == 1);
    third.toggle();
    CHECK(third.checked() && selected == 1);
    first.setChecked(true);
    CHECK(first.checked() && !third.checked() && selected == 1);
    first.parent()->removeChild(second);
    first.toggle();
    CHECK(first.checked());
}

TEST(oneDecodedPictureCanBePaintedSeveralTimesAndSurviveDetaching) {
    struct Gallery final : Widget {
        Picture picture;
        void paint(PaintContext& context) override {
            picture.draw(context, {0, 0, 40, 40});
            picture.draw(context, {60, 0, 50, 60});
        }
        void onRootChanged() override { picture.releaseTexture(); }
    };
    UiRoot root{tests::testContext()};
    const auto count = tests::testContext().images->count();
    auto gallery = std::make_unique<Gallery>();
    auto& picture = gallery->picture;
    CHECK(picture.load(R"(<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24"><circle cx="12" cy="12" r="10" fill="blue"/></svg>)"));
    root.setSize({150, 80});
    root.setContent(std::move(gallery));
    paint::DrawList draw;
    root.paint(draw);
    CHECK(tests::testContext().images->count() == count + 1);
    CHECK(!picture.load("broken") && picture.size().width == 24);
    picture.releaseTexture();
    CHECK(tests::testContext().images->count() == count);
    root.paint(draw);
    CHECK(tests::testContext().images->count() == count + 1);
    root.setContent({});
    CHECK(tests::testContext().images->count() == count);
}

TEST(imageViewsKeepTheLastValidPictureAndUploadItOnlyOnce) {
    UiRoot root{tests::testContext()};
    const auto count = tests::testContext().images->count();
    auto image = std::make_unique<ImageView>();
    auto& view = *image;
    CHECK(view.setImage(R"(<svg xmlns="http://www.w3.org/2000/svg" width="120" height="80"><rect width="120" height="80" fill="red"/></svg>)"));
    CHECK(view.imageSize().width == 120 && view.imageSize().height == 80);
    CHECK(!view.setImage("broken") && view.imageSize().height == 80);
    root.setSize({200, 140});
    root.setContent(std::move(image));
    paint::DrawList draw;
    root.paint(draw);
    CHECK(tests::testContext().images->count() == count + 1);
    std::uint8_t pixels[]{255, 0, 0, 255, 0, 0, 127, 127};
    CHECK(!view.setPixels({2, 2}, pixels) && view.imageSize().width == 120);
    CHECK(view.setPixels({2, 1}, pixels));
    root.paint(draw);
    CHECK(view.picture().pixels()[1] == 0x7f7f0000u);
    pixels[0] = 42;
    CHECK(view.picture().pixels()[0] == 0xff0000ffu);
    CHECK(view.setPixels({2, 1}, pixels));
    root.paint(draw);
    CHECK(view.picture().pixels()[0] == 0xff00002au);
    view.setFit(ImageView::Fit::Cover);
    root.paint(draw);
    CHECK(tests::testContext().images->count() == count + 1);
    view.clear();
    CHECK(view.imageSize().empty() && tests::testContext().images->count() == count);
}

TEST(colorHexUsesSrgbBytesAndOptionalTrailingAlpha) {
    CHECK(colorHex(*colorFromHex("08aBfF")) == "#08ABFF");
    CHECK(colorHex(*colorFromHex("#08aBfF4f", true), true) == "#08ABFF4F");
    CHECK(colorHex(*colorFromHex("000000", true), true) == "#000000FF");
    CHECK(!colorFromHex("#ff00ff00") && !colorFromHex("#fffff") && !colorFromHex("12fg00"));
}

TEST(theColorPickerCommitsOnlyOnAcceptAndRestoresTheOriginal) {
    tests::FakeHost host;
    UiRoot root{tests::testContext(), &host};
    std::vector<std::string> changes;
    auto picker = std::make_unique<ColorPicker>(ColorPicker::Props{
        .alpha = true, .onChanged = [&](Color color) { changes.push_back(colorHex(color, true)); }});
    auto& view = *picker;
    root.setContent(std::move(picker));
    view.setColor({1, 0, 0, .5f});
    for (const bool accept : {false, true}) {
        view.click();
        CHECK(host.open().size() == 1 && host.open().front()->modal);
        auto& popup = host.open().front()->root;
        auto& dialog = dynamic_cast<Dialog&>(*popup.content());
        auto& editor = *dialog.children()[1];
        paint::DrawList draw;
        popup.paint(draw);
        const auto click = [&](Point pt) {
            for (bool down : {true, false})
                popup.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, down, 1, editor.mapToRoot(pt)});
        };
        click({104, 106});
        auto& hex = dynamic_cast<LineEdit&>(*editor.children()[3]);
        CHECK(hex.text() == "#FFFFFF80");
        click({280, 54});
        CHECK(hex.text() == "#FF000080");
        click({230, 106});
        CHECK(hex.text() == "#80000080");
        CHECK(changes.empty());
        dialog.close(accept ? 0u : 1u);
    }
    CHECK(changes.size() == 1 && changes.front() == "#80000080");
}

TEST(draggingFromBlackPicksAVisibleColorAndKeepsTrackingOutsideTheWheel) {
    UiRoot root{tests::testContext()};
    Color picked;
    root.setContent(makeColorEditor({0, 0, 0}, [&](Color c) { picked = c; }));
    root.setSize({414, 344});
    root.layout();
    root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 1, {205, 106}});
    CHECK(colorHex(picked) == "#FF0000");
    root.dispatch(platform::MouseMoved{1, {-30, 106}});
    CHECK(colorHex(picked) == "#00FFFF");
    root.dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 1, {-30, 106}});
    root.dispatch(platform::MouseMoved{1, {104, 106}});
    CHECK(colorHex(picked) == "#00FFFF");
}
