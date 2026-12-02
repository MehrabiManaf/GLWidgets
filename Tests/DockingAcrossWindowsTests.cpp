// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
// Docking across windows, with windows that are only roots at places of a pretend screen: major tabs moved from one window
// to another, torn off into a new one, a window dragged by its only tab and merged; panels floated, docked back, sent home
// when their window closes, hidden with their area and closed with it.
#include "Check.hpp"
#include "TestUi.hpp"

#include <GLWidgets/Charts/Gauge.hpp>
#include <GLWidgets/Charts/LineChart.hpp>
#include <GLWidgets/Paint/DrawList.hpp>
#include <GLWidgets/Paint/Painter.hpp>
#include <GLWidgets/Widgets/Docking.hpp>
#include <GLWidgets/Widgets/DockingHost.hpp>
#include <GLWidgets/Widgets/MajorTabs.hpp>
#include <GLWidgets/Widgets/UiRoot.hpp>
#include <GLWidgets/Widgets/ToolBar.hpp>
#include <GLWidgets/Widgets/TreeView.hpp>
#include <GLWidgets/Widgets/WindowFrame.hpp>
#include <GLWidgets/Widgets/Workspace.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace glw;

namespace {

// The windows on a pretend desktop, with the one in front first.
struct Screen final : DockingHost {
    struct Win {
        tests::FakeHost host;               // its closeWindow counts: closing
        std::unique_ptr<UiRoot> root;
        Point position;
        float screenUnitsPerDip = 1;
        bool visible = true;
        float opacity = 1;
        bool closing = false;
        bool told = false;                  // its root was told it closes
        int serial = 0;                     // the order it was opened in
        const UiRoot* owner = nullptr;
        LocalizedText title;
    };

    UiContext context{tests::testContext()};
    std::vector<std::unique_ptr<Win>> all;
    Point mouse;
    int captures = 0;
    int opened = 0;
    bool places = true;                 // false: as on Wayland, the system places the windows
    bool carries = false;               // ... and carries drags between them (Wayland's drag-and-drop)
    std::optional<SystemDrag> systemDrag;
    int systemDrags = 0;
    std::optional<Point> preview;       // showWindowPreview's
    Size previewSize;

    Screen() { context.docking = this; }

    // A window at `position` showing `content` in a frame, with `titleCenter` in its title bar.
    Win& open(std::unique_ptr<Widget> content, Point position, Size size, std::unique_ptr<Widget> titleCenter = nullptr) {
        auto w = std::make_unique<Win>();
        w->root = std::make_unique<UiRoot>(context, &w->host);
        w->root->setSize(size);
        auto frame = std::make_unique<WindowFrame>(std::move(content));
        if (titleCenter)
            frame->titleBar().setCenter(std::move(titleCenter));
        w->root->setContent(std::move(frame));
        w->position = position;
        w->serial = opened++;
        all.insert(all.begin(), std::move(w));
        all.front()->root->layout();
        return *all.front();
    }

    Win* find(const UiRoot& root) const {
        for (const auto& w : all) {
            if (w->root.get() == &root)
                return w.get();
        }
        return nullptr;
    }

    bool closing(const Win& w) const { return w.closing || w.host.closed > 0; }

    // What the application does after the events: the windows closed are told, then go.
    void closeWindows() {
        for (bool told = true; told;) {
            told = false;
            for (std::size_t i = 0; i < all.size(); ++i) {
                if (Win& w = *all[i]; closing(w) && !w.told) {
                    w.told = true;
                    w.root->windowClosing();
                    told = true;
                }
            }
        }
        for (;;) {
            const auto it = std::find_if(all.begin(), all.end(), [&](const auto& w) { return closing(*w); });
            if (it == all.end())
                break;
            std::unique_ptr<Win> closed = std::move(*it);
            all.erase(it);
            closed.reset();
        }
    }

    void layout() {
        for (const auto& w : all)
            w->root->layout();
    }

    Point fromScreen(const Win& w, Point point) const {
        return (point - w.position) * (1 / w.screenUnitsPerDip);
    }

    // The mouse, at `screen`, given to `w` (the window it was pressed in).
    void press(Win& w, Point screen) {
        mouse = screen;
        w.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 1, fromScreen(w, screen)});
    }
    void moveTo(Win& w, Point screen) {
        mouse = screen;
        w.root->dispatch(platform::MouseMoved{1, fromScreen(w, screen)});
    }
    void release(Win& w, Point screen) {
        mouse = screen;
        w.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 1, fromScreen(w, screen)});
    }
    void drag(Win& w, Point from, Point to) {
        press(w, from);
        moveTo(w, {from.x + 10, from.y});
        moveTo(w, {(from.x + to.x) / 2, (from.y + to.y) / 2});
        moveTo(w, to);
        release(w, to);
        closeWindows();
        layout();
    }

    // ---- DockingHost ----

    bool placesWindows() const override { return places; }
    Point mouseOnScreen() const override { return mouse; }
    Point toScreen(const UiRoot& root, Point point) const override {
        const Win* w = find(root);
        return w ? point * w->screenUnitsPerDip + w->position : point;
    }
    Hit windowAt(Point screen, const UiRoot* except) const override {
        for (const auto& w : all) {
            const Size size = w->root->size();
            if (w->root.get() != except && w->visible && !closing(*w) &&
                Rect{0, 0, size.width, size.height}.contains(fromScreen(*w, screen)))
                return {w->root.get(), fromScreen(*w, screen)};
        }
        return {};
    }
    void captureMouse(bool capture) override { captures += capture ? 1 : -1; }
    bool supportsSystemDrag() const override { return carries; }
    bool startSystemDrag(const UiRoot&, SystemDrag drag) override {
        if (!carries)
            return false;
        systemDrag = std::move(drag);
        ++systemDrags;
        return true;
    }
    void cancelSystemDrag() override { systemDrag.reset(); }
    std::vector<UiRoot*> windows() const override {
        std::vector<const Win*> byOrder;
        for (const auto& w : all)
            byOrder.push_back(w.get());
        std::sort(byOrder.begin(), byOrder.end(), [](const Win* a, const Win* b) { return a->serial < b->serial; });
        std::vector<UiRoot*> roots;
        for (const Win* w : byOrder)
            roots.push_back(w->root.get());
        return roots;
    }
    UiRoot& openWindow(NewWindow window) override {
        Win& w = open(std::move(window.content), window.position, window.size, std::move(window.titleCenter));
        if (!window.titleBar)
            static_cast<WindowFrame&>(*w.root->content()).titleBar().setVisible(false);
        w.owner = window.owner;
        w.title = window.title;
        return *w.root;
    }
    void closeWindow(const UiRoot& root) override {
        if (Win* w = find(root))
            w->closing = true;
    }
    bool closing(const UiRoot& root) const override {
        const Win* w = find(root);
        return !w || closing(*w);
    }
    void setWindowVisible(const UiRoot& root, bool visible) override {
        if (Win* w = find(root))
            w->visible = visible;
    }
    void setWindowOwner(const UiRoot& root, const UiRoot* owner) override {
        if (Win* w = find(root))
            w->owner = owner;
    }
    void raiseWindow(const UiRoot& root) override {
        const auto it = std::find_if(all.begin(), all.end(), [&](const auto& w) { return w->root.get() == &root; });
        if (it != all.end())
            std::rotate(all.begin(), it, it + 1);
    }
    Point windowPosition(const UiRoot& root) const override {
        const Win* w = find(root);
        return w ? w->position : Point{};
    }
    void moveWindow(const UiRoot& root, Point position) override {
        if (Win* w = find(root))
            w->position = position;
    }
    void setWindowOpacity(const UiRoot& root, float opacity) override {
        if (Win* w = find(root))
            w->opacity = opacity;
    }
    void showWindowPreview(std::optional<Point> position, Size size) override {
        preview = position;
        previewSize = size;
    }
};

// A window of documents: its major tabs, their strip in the title bar.
struct Documents {
    MajorTabs* tabs = nullptr;
    Screen::Win* window = nullptr;

    Documents(Screen& screen, Point position, std::initializer_list<const char*> titles) {
        auto t = std::make_unique<MajorTabs>();
        tabs = t.get();
        for (const char* title : titles)
            tabs->addTab(title, std::make_unique<Widget>());
        tabs->setActive(0);
        auto strip = tabs->makeStrip();
        window = &screen.open(std::move(t), position, {800, 600}, std::move(strip));
    }
};

// The screen point of the middle of major tab `index` of `tabs`' window.
Point majorTab(const Screen& screen, const MajorTabs& tabs, std::size_t index) {
    const UiRoot* r = tabs.root();
    // the strip: the title bar's center, found from the root down
    const MajorTabStrip* strip = nullptr;
    std::vector<const Widget*> todo{r->content()};
    while (!todo.empty() && !strip) {
        const Widget* w = todo.back();
        todo.pop_back();
        strip = dynamic_cast<const MajorTabStrip*>(w);
        for (const auto& child : w->children())
            todo.push_back(child.get());
    }
    const Widget& tab = *strip->children()[0]->children()[index];
    return tab.mapToRoot({tab.size().width / 2, tab.size().height / 2}) + screen.windowPosition(*r);
}

// The strip of `tabs`' window, in its title bar.
MajorTabStrip* stripOf(const MajorTabs& tabs) {
    std::vector<Widget*> todo{tabs.root()->content()};
    while (!todo.empty()) {
        Widget* w = todo.back();
        todo.pop_back();
        if (auto* strip = dynamic_cast<MajorTabStrip*>(w))
            return strip;
        for (const auto& child : w->children())
            todo.push_back(child.get());
    }
    return nullptr;
}

std::vector<std::string> titles(const MajorTabs& tabs) {
    std::vector<std::string> result;
    for (std::size_t i = 0; i < tabs.count(); ++i)
        result.push_back(tabs.title(i).source);
    return result;
}

DockPanel panel(const std::string& id) {
    return DockPanel{id, LocalizedText(id), std::make_unique<Widget>()};
}

// A window with a dock area: graph, palette at its start.
struct Tools {
    DockArea* area = nullptr;
    DockTabs* graph = nullptr;
    Screen::Win* window = nullptr;

    Tools(Screen& screen, Point position, DockPanel palette = panel("palette")) {
        auto a = std::make_unique<DockArea>();
        area = a.get();
        graph = &area->addPanel(panel("graph"));
        area->addPanel(std::move(palette), graph, DockSide::Start, 0.3f);
        window = &screen.open(std::move(a), position, {800, 600});
    }
};

// The screen point of the tab of panel `id`.
Point panelTab(const Screen& screen, const DockArea& area, const std::string& id) {
    DockTabs* tabs = area.tabsOf(id);
    const Widget& tab = *tabs->children()[0]->children()[*tabs->indexOf(id)];
    return tab.mapToRoot({10, 10}) + screen.windowPosition(*tabs->root());
}

} // namespace

TEST(majorTabMovesToAnotherWindow) {
    Screen screen;
    Documents a(screen, {0, 0}, {"one", "two"});
    Documents b(screen, {1000, 0}, {"three"});

    // "two" onto the end of b's strip: it goes there, shown; a keeps "one"
    const Point end = majorTab(screen, *b.tabs, 0) + Point{60, 0};
    screen.drag(*a.window, majorTab(screen, *a.tabs, 1), end);
    CHECK((titles(*a.tabs) == std::vector<std::string>{"one"}));
    CHECK((titles(*b.tabs) == std::vector<std::string>{"three", "two"}));
    CHECK(b.tabs->active() == 1 && b.tabs->content(1)->visible());
    CHECK(screen.all.front()->root.get() == b.tabs->root());     // raised
    CHECK(screen.all.size() == 2 && screen.captures == 0);
}

TEST(windowDraggedByItsOnlyTabMerges) {
    Screen screen;
    Documents b(screen, {1000, 0}, {"three", "four"});
    Documents a(screen, {0, 0}, {"one"});

    // the only tab drags its window: it follows the mouse
    const Point from = majorTab(screen, *a.tabs, 0);
    screen.press(*a.window, from);
    screen.moveTo(*a.window, {from.x + 10, from.y});
    screen.moveTo(*a.window, {from.x + 200, from.y + 100});
    CHECK(a.window->position.x == 190 && a.window->position.y == 100);
    CHECK(a.window->opacity < 1 && !screen.preview);       // seen through while it moves; no window would open
    screen.release(*a.window, {from.x + 200, from.y + 100});
    screen.closeWindows();
    CHECK(a.window->opacity == 1);
    CHECK(screen.all.size() == 2 && a.tabs->count() == 1);

    // let go over b's strip: its tab goes there, and the window, empty, closes
    screen.layout();
    const Point start = majorTab(screen, *a.tabs, 0);
    const Point onto = majorTab(screen, *b.tabs, 0);
    screen.drag(*a.window, start, onto);
    CHECK(screen.all.size() == 1);
    CHECK((titles(*b.tabs) == std::vector<std::string>{"one", "three", "four"}) ||
          (titles(*b.tabs) == std::vector<std::string>{"three", "one", "four"}));
}

TEST(windowMovedByTheSystemByItsTitleBarMergesAllItsTabs) {
    Screen screen;
    Documents a(screen, {0, 0}, {"one", "two"});
    a.tabs->setActive(1);
    Documents b(screen, {1000, 0}, {"three"});
    screen.layout();
    // its title bar stays the system's caption: the system moves the window (snapped to the screen's edges)
    const Point empty = majorTab(screen, *a.tabs, 1) + Point{200, 0};
    CHECK(a.window->root->windowHitTest(empty - a.window->position) == platform::HitArea::Caption);
    MajorTabStrip& strip = *stripOf(*a.tabs);

    // as it moves (its host tells the strip): seen through; over another window's strip, nothing yet
    screen.mouse = {empty.x + 100, empty.y + 300};
    a.window->position = {100, 300};
    strip.systemMoved();
    CHECK(a.window->opacity < 1);
    // let go elsewhere: it stays, as it is
    strip.systemMoveEnded();
    screen.closeWindows();
    CHECK(a.window->opacity == 1 && screen.all.size() == 2 && a.tabs->count() == 2);

    // moved over b's strip and let go there: all its tabs go there in order, the one it showed shown; it closes
    const Point onto = majorTab(screen, *b.tabs, 0) + Point{60, 0};
    screen.mouse = onto;
    a.window->position = onto - Point{200, 15};
    strip.systemMoved();
    strip.systemMoveEnded();
    screen.closeWindows();
    screen.layout();
    CHECK(screen.all.size() == 1);
    CHECK((titles(*b.tabs) == std::vector<std::string>{"three", "one", "two"}));
    CHECK(b.tabs->active() == 2 && b.tabs->content(2)->visible());
}

TEST(majorTabTornOffIntoANewWindow) {
    Screen screen;
    Documents a(screen, {0, 0}, {"one", "two", "three"});
    int added = 0;
    a.tabs->setOnNewTab([&](MajorTabs& into) {
        ++added;
        into.addTab("new", std::make_unique<Widget>());
    });
    screen.layout();        // the strip has a + now

    // let go far below the strip: a window of its own, with the same handlers
    screen.drag(*a.window, majorTab(screen, *a.tabs, 1), {300, 900});
    CHECK((titles(*a.tabs) == std::vector<std::string>{"one", "three"}));
    CHECK(screen.all.size() == 2);
    Screen::Win& torn = *screen.all.front();
    CHECK(torn.title.source == "two" && torn.owner == nullptr);
    CHECK(torn.position.y > 600);
    // its tabs: the one dragged, with a + that calls the handler with them
    auto* frame = dynamic_cast<WindowFrame*>(torn.root->content());
    auto* tornTabs = frame ? dynamic_cast<MajorTabs*>(frame->content()) : nullptr;
    CHECK(tornTabs && (titles(*tornTabs) == std::vector<std::string>{"two"}));
    const auto* strip = dynamic_cast<MajorTabStrip*>(frame->titleBar().center());
    CHECK(strip && strip->tabs() == tornTabs);
    const Widget& plus = *strip->children()[0]->children()[1];
    const Point p = plus.mapToRoot({plus.size().width / 2, plus.size().height / 2}) + torn.position;
    screen.press(torn, p);
    screen.release(torn, p);
    CHECK(added == 1 && tornTabs->count() == 2);

    // its last tab's × closes it
    screen.layout();
    tornTabs->removeTab(1);
    screen.layout();
    const Widget& tab = *strip->children()[0]->children()[0];
    const Point close = tab.mapToRoot({tab.size().width - 18, tab.size().height / 2}) + torn.position;
    screen.press(torn, close);
    screen.release(torn, close);
    screen.closeWindows();
    CHECK(screen.all.size() == 1);
}

TEST(panelFloatsAndDocksBack) {
    Screen screen;
    Tools t(screen, {0, 0});

    // let go out of the window: a floating window above it, with the panel
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2);
    Screen::Win& floating = *screen.all.front();
    CHECK(floating.owner == t.window->root.get() && floating.title.source == "palette");
    CHECK(t.area->floatingAreas().size() == 1);
    DockArea* away = t.area->floatingAreas()[0];
    CHECK(away->floating() && away->home() == t.area && t.area->tabsOf("palette")->area() == away);
    CHECK(t.area->panelIds().size() == 2);      // the floating windows' panels too
    CHECK(t.area->tabsOf("graph")->parent() == t.area);     // the split it left gave way

    // no title bar: the tab bar is, with the buttons at its end (dragging the window itself, docking as it goes)
    auto& frame = static_cast<WindowFrame&>(*floating.root->content());
    CHECK(!frame.titleBar().visible());
    const DockTabs& stack = *away->tabsOf("palette");
    const Widget& firstTab = *stack.children()[0]->children()[0];
    const float barMiddle = firstTab.mapToRoot({}).y + firstTab.size().height / 2;
    const float afterTab = firstTab.mapToRoot({}).x + firstTab.size().width + 10;
    CHECK(floating.root->windowHitTest({afterTab, barMiddle}) == platform::HitArea::Client);
    CHECK(floating.root->windowHitTest(firstTab.mapToRoot({10, 10})) == platform::HitArea::Client);
    // the buttons at its end (at its start, as macOS has them)
    const bool atStart = screen.context.theme.frame.buttonsAtStart;
    const Point close{atStart ? 20.0f : floating.root->size().width - 20, barMiddle};
    CHECK(dynamic_cast<const WindowButton*>(floating.root->widgetAt(close)) != nullptr);
    CHECK(floating.root->windowHitTest(close) == platform::HitArea::Client);
    // the tabs leave the buttons room
    if (atStart)
        CHECK(firstTab.mapToRoot({}).x > close.x + 40);
    else
        CHECK(firstTab.mapToRoot({}).x + firstTab.size().width < close.x - 40);

    // its only tab drags the floating window
    const Point from = panelTab(screen, *t.area, "palette");
    const Point before = floating.position;
    screen.press(floating, from);
    screen.moveTo(floating, {from.x + 10, from.y});
    screen.moveTo(floating, {from.x + 50, from.y + 40});
    // (from where it was when the drag began, past the threshold)
    CHECK(floating.position.x == before.x + 40 && floating.position.y == before.y + 40);
    // over the graph's stack: shown there, and docked there when let go
    const Point onto = t.graph->mapToRoot(t.graph->guide(DockSide::Center).center()) + t.window->position;
    screen.moveTo(floating, onto);
    screen.release(floating, onto);
    screen.closeWindows();
    screen.layout();
    CHECK(screen.all.size() == 1);
    CHECK(t.area->tabsOf("palette") == t.area->tabsOf("graph"));
    CHECK(t.area->floatingAreas().empty());
}

TEST(floatingPanelsGoHomeAndFollowTheirArea) {
    Screen screen;
    Tools t(screen, {0, 0});
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2);

    // the area hidden (its major tab not shown): its floating windows hide; shown again, they show
    t.area->setVisible(false);
    CHECK(!screen.all.front()->visible);
    t.area->setVisible(true);
    CHECK(screen.all.front()->visible);

    // the floating window closed, with no one to tell of its panels closed: its panel goes back to the area
    screen.all.front()->host.closeWindow();
    screen.closeWindows();
    CHECK(screen.all.size() == 1);
    CHECK(t.area->tabsOf("palette") && t.area->tabsOf("palette")->area() == t.area);

    // ... with someone to tell: its panel closed, as by its tab, the application given it
    std::string closed;
    t.area->setOnPanelClosed([&](DockPanel p) { closed = p.id; });
    screen.layout();
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2);
    screen.all.front()->host.closeWindow();
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && closed == "palette" && !t.area->tabsOf("palette"));
    // (back, for what follows)
    t.area->addPanel({.id = "palette", .title = LocalizedText("Palette"), .content = std::make_unique<Widget>()});
    t.area->setOnPanelClosed({});

    // floated again, then the area goes: its floating windows close
    screen.layout();
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2);
    auto* frame = dynamic_cast<WindowFrame*>(t.window->root->content());
    frame->setContent(nullptr);
    screen.closeWindows();
    CHECK(screen.all.size() == 1);
}

TEST(outlinesWhereAWindowWouldOpen) {
    Screen screen;
    Documents a(screen, {0, 0}, {"one", "two"});

    // a major tab out of every strip: the outline of its window, the size of this one; back on the strip, none
    const Point from = majorTab(screen, *a.tabs, 1);
    screen.press(*a.window, from);
    screen.moveTo(*a.window, {from.x + 10, from.y});
    screen.moveTo(*a.window, {300, 900});
    CHECK(screen.preview && screen.preview->y > 600 && screen.previewSize == Size{800, 600});
    screen.moveTo(*a.window, from);
    CHECK(!screen.preview);
    screen.release(*a.window, from);
    CHECK(screen.all.size() == 1 && !screen.preview);

    // a panel: no outline, its window itself
    Tools t(screen, {0, 1000});
    const Point tab = panelTab(screen, *t.area, "palette");
    screen.press(*t.window, tab);
    screen.moveTo(*t.window, {tab.x + 10, tab.y});
    screen.moveTo(*t.window, {1200, 1300});
    CHECK(!screen.preview && screen.all.size() == 3);
    screen.release(*t.window, {1200, 1300});
    screen.closeWindows();
    CHECK(!screen.preview);
}

TEST(panelFloatsAsSoonAsItLeavesItsTabBar) {
    Screen screen;
    Tools t(screen, {0, 0});
    const std::size_t graphPanels = t.graph->count();

    // along its tab bar: still in its stack
    const Point tab = panelTab(screen, *t.area, "palette");
    screen.press(*t.window, tab);
    screen.moveTo(*t.window, {tab.x + 10, tab.y});
    screen.moveTo(*t.window, {tab.x + 12, tab.y + 10});
    CHECK(screen.all.size() == 1 && t.area->tabsOf("palette")->area() == t.area);

    // down into its own area (another stack of it, the graph): it floats at once, in a window under the mouse, seen
    // through, without the focus; the drag goes on with that window
    const Point inGraph = t.graph->mapToRoot({60, 200});
    screen.moveTo(*t.window, inGraph);
    CHECK(screen.all.size() == 2);
    Screen::Win& torn = *screen.all.front();
    CHECK(t.area->tabsOf("palette")->area()->floating() && torn.opacity < 1);
    const Point at = torn.position;
    screen.moveTo(*t.window, {inGraph.x + 30, inGraph.y + 20});
    CHECK(torn.position.x == at.x + 30 && torn.position.y == at.y + 20);

    // over the graph's End guide: shown there; let go, it docks: the floating window goes
    const Point guide = t.graph->mapToRoot(t.graph->guide(DockSide::End).center());
    screen.moveTo(*t.window, guide);
    screen.release(*t.window, guide);
    screen.closeWindows();
    screen.layout();
    CHECK(screen.all.size() == 1 && screen.captures == 0);
    DockTabs* palette = t.area->tabsOf("palette");
    CHECK(palette && palette->area() == t.area && palette != t.graph);
    CHECK(palette->mapToRoot({}).x > t.graph->mapToRoot({}).x);      // at its end
    CHECK(t.graph->count() == graphPanels);

    // let go on no guide: it stays floating where it is, raised
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {500, 300});
    CHECK(screen.all.size() == 2 && screen.all.front()->root.get() == t.area->tabsOf("palette")->root());
    CHECK(screen.all.front()->opacity == 1);
}

TEST(tearOffKeepsThePointPressedInTheTabAndThePanelSize) {
    for (const bool atStart : {false, true}) {
        Screen screen;
        screen.context.theme = Theme::dark(ThemeStyle::Solid);
        screen.context.theme.frame.buttonsAtStart = atStart;
        Tools tools(screen, {100, 50});
        DockTabs& source = *tools.area->tabsOf("palette");
        const Size before = source.size();
        const Widget& original = *source.children().front()->children().front();
        const Point grab{15, 9};
        const Point press = original.mapToRoot(grab) + tools.window->position;
        const Point move = press + Point{310, 170};

        screen.press(*tools.window, press);
        screen.moveTo(*tools.window, move);
        CHECK(screen.all.size() == 2);
        auto* floated = tools.area->tabsOf("palette");
        if (!floated || !floated->area()->floating())
            continue;
        auto& window = *screen.find(*floated->root());
        const Widget& tab = *floated->children().front()->children().front();
        const Point actual = screen.toScreen(*window.root, tab.mapToRoot(grab));
        CHECK(std::abs(actual.x - move.x) < 1 && std::abs(actual.y - move.y) < 1);
        CHECK(std::abs(floated->size().width - before.width) < 1 &&
              std::abs(floated->size().height - before.height) < 1);
        screen.release(*tools.window, move);
    }
}

TEST(dragDockKeepsSmallPanelsAndSplitsLargePanelsEvenly) {
    for (const bool large : {false, true}) {
        for (const DockSide side : {DockSide::End, DockSide::Bottom}) {
            for (const bool restricted : {false, true}) {
                Screen screen;
                screen.context.theme = Theme::dark(ThemeStyle::Solid);
                screen.places = !restricted;
                screen.carries = restricted;
                Tools tools(screen, {0, 0});
                tools.area->toggleFloating("palette");
                screen.layout();
                auto& palette = *tools.area->tabsOf("palette");
                auto& floating = *screen.find(*palette.root());
                floating.position = {960, 50};
                floating.root->setSize(large ? Size{650, 470} : Size{182, 151});
                screen.layout();
                const auto length = [side](const Widget& pane) {
                    return side == DockSide::End ? pane.size().width : pane.size().height;
                };
                const float before = length(palette);
                const float half = (length(*tools.graph) - screen.context.theme.dock.splitter.thickness) / 2;
                CHECK((before > half) == large);
                const Point tab = panelTab(screen, *tools.area, "palette");
                const Point drop = tools.graph->mapToRoot(tools.graph->guide(side).center());
                if (restricted) {
                    screen.press(floating, tab);
                    screen.moveTo(floating, tab + Point{12, 0});
                    CHECK(screen.systemDrag);
                    if (auto drag = std::exchange(screen.systemDrag, std::nullopt)) {
                        drag->moved(tools.window->root.get(), drop);
                        drag->ended(tools.window->root.get(), drop);
                        screen.closeWindows();
                        screen.layout();
                    }
                } else {
                    screen.drag(floating, tab, drop + tools.window->position);
                }
                const auto* landed = tools.area->tabsOf("palette");
                CHECK(screen.all.size() == 1 && landed && landed->root() == tools.window->root.get());
                CHECK(landed && std::abs(length(*landed) - std::min(before, half)) < 1);
                if (large && landed)
                    CHECK(std::abs(length(*landed) - length(*tools.graph)) < 1);
            }
        }
    }
}

TEST(floatingWindowDraggedByItsTitleDocksAllItsPanels) {
    Screen screen;
    Tools t(screen, {0, 0});
    // a floating window with two panels: inspector floated, then palette dropped on its middle guide
    t.area->addPanel(panel("inspector"), t.graph, DockSide::End, 0.6f);      // wide enough for two tabs and the buttons
    screen.layout();
    screen.drag(*t.window, panelTab(screen, *t.area, "inspector"), {1200, 300});
    Screen::Win& floating = *screen.all.front();
    screen.layout();
    DockTabs& inspector = *t.area->tabsOf("inspector");
    const Point middle = inspector.mapToRoot(inspector.guide(DockSide::Center).center()) + floating.position;
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), middle);
    CHECK(screen.all.size() == 2 && t.area->tabsOf("palette") == t.area->tabsOf("inspector"));

    // its title (its tab bar after the tabs): a double click maximizes it
    screen.layout();
    DockTabs& stack = *t.area->tabsOf("palette");
    const Widget& lastTab = *stack.children()[0]->children()[1];
    const Point title = lastTab.mapToRoot({lastTab.size().width + 15, lastTab.size().height / 2}) + floating.position;
    CHECK(dynamic_cast<const WindowButton*>(floating.root->widgetAt(title - floating.position)) == nullptr);
    floating.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 2, title - floating.position});
    floating.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 2, title - floating.position});
    CHECK(floating.host.toggled == 1);

    // dragged by it: the window follows, seen through; let go on the graph's middle guide, both panels dock there
    const Point before = floating.position;
    screen.press(floating, title);
    screen.moveTo(floating, {title.x + 10, title.y});
    screen.moveTo(floating, {title.x + 40, title.y + 30});
    CHECK(floating.position.x == before.x + 30 && floating.position.y == before.y + 30 && floating.opacity < 1);
    const Point graphMiddle = t.graph->mapToRoot(t.graph->guide(DockSide::Center).center()) + t.window->position;
    screen.moveTo(floating, graphMiddle);
    screen.release(floating, graphMiddle);
    screen.closeWindows();
    CHECK(screen.all.size() == 1);
    CHECK(t.area->tabsOf("palette") == t.graph && t.area->tabsOf("inspector") == t.graph && t.graph->count() == 3);
}

TEST(floatButtonFloatsAndDocksBack) {
    Screen screen;
    Tools t(screen, {0, 0});
    CHECK(t.area->tabsOf("palette")->children()[1]->children().empty());
    auto& group = t.area->addPanel(panel("other"), t.area->tabsOf("palette"));
    group.setActive(*group.indexOf("palette"));
    // The float button belongs to a stack with more than one panel.
    auto floatButton = [&](DockTabs& tabs) -> Point {
        const Widget& tools = *tabs.children()[1];
        const Widget& button = *tools.children().back();
        return button.mapToRoot({12, 12}) + screen.windowPosition(*tabs.root());
    };
    screen.layout();
    const Point p = floatButton(*t.area->tabsOf("palette"));
    screen.press(*t.window, p);
    screen.release(*t.window, p);
    screen.closeWindows();
    CHECK(screen.all.size() == 2 && t.area->tabsOf("palette")->area()->floating());

    // A floating stack of one has no button. The dock command remains available.
    screen.layout();
    CHECK(t.area->tabsOf("palette")->children()[1]->children().empty());
    t.area->tabsOf("palette")->area()->toggleFloating("palette");
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && t.area->tabsOf("palette")->area() == t.area);
}

// Floated, a panel rises into its window from behind it, and docked back, it lands where its style says so
// (DockStyle::rising, landing): what it paints comes into its place, tested by depth meanwhile, then is where it is; a
// style without them shows it there at once.
TEST(aPanelDockedBackLandsAsItsStyleSays) {
    tests::testScheduler().setAnimationsEnabled(true);
    for (const ThemeStyle style : {ThemeStyle::Studio, ThemeStyle::Solid, ThemeStyle::Glass}) {
        Screen screen;
        screen.context.theme = Theme::dark(style);
        screen.context.theme.dock.variedArrivals = false;          // exercise the cascading and rising alternatives
        Tools t(screen, {0, 0});
        screen.layout();
        t.area->toggleFloating("palette");
        screen.closeWindows();
        screen.layout();
        const bool landing = style != ThemeStyle::Studio;
        // floated: rising into its window from behind it (drawn over what is there as it comes: no depth test)
        paint::DrawList floated;
        screen.all.front()->root->paint(floated);
        CHECK(!floated.depth && (!landing || (!floated.sceneVertices.empty() && floated.sceneVertices.front().center[2] < -10)));
        tests::advance(screen.context.theme.dock.rising + std::chrono::milliseconds(50));
        t.area->tabsOf("palette")->area()->toggleFloating("palette");
        screen.closeWindows();
        CHECK(t.area->tabsOf("palette")->area() == t.area);
        paint::DrawList list;
        t.window->root->paint(list);
        // landing from where it was in its floating window: lifted toward the camera, coming down from there together
        CHECK(!list.depth && list.sceneVertices.empty() != landing &&
              (!landing || std::any_of(list.sceneVertices.begin(), list.sceneVertices.end(), [](const paint::SceneVertex& v) { return v.center[2] > 10; })));
        // once it has landed: as it is
        tests::advance(screen.context.theme.dock.landing + std::chrono::milliseconds(50));
        t.window->root->paint(list);
        CHECK(!list.depth);
    }
    tests::testScheduler().setAnimationsEnabled(false);
}

namespace {

DockPanel globalPanel(const std::string& id) {
    DockPanel p = panel(id);
    p.scope = DockScope::Global;
    return p;
}

// A window as an editor has it: its major tabs (a script each, with its own panels) in the middle of an area of global
// panels: files at its start, the log at its bottom.
struct Editor {
    DockArea* global = nullptr;
    MajorTabs* documents = nullptr;
    DockArea* script = nullptr;         // the first script's area
    Screen::Win* window = nullptr;

    Editor(Screen& screen, Point position) {
        auto tabs = std::make_unique<MajorTabs>();
        documents = tabs.get();
        for (const char* name : {"one", "two"}) {
            auto area = std::make_unique<DockArea>();
            DockTabs& graph = area->addPanel(panel(std::string("graph ") + name));
            area->addPanel(panel(std::string("palette ") + name), &graph, DockSide::Start, 0.3f);
            if (!script)
                script = area.get();
            documents->addTab(name, std::move(area));
        }
        documents->setActive(0);
        auto strip = documents->makeStrip();
        auto outer = std::make_unique<DockArea>(DockScope::Global);
        global = outer.get();
        outer->setCenter(std::move(tabs));
        outer->addPanel(globalPanel("files"), nullptr, DockSide::Start, 0.2f);
        outer->addPanel(globalPanel("log"), nullptr, DockSide::Bottom, 0.25f);
        window = &screen.open(std::move(outer), position, {1000, 700}, std::move(strip));
    }
};

} // namespace

TEST(globalPanelsDockAroundTheMajorTabs) {
    Screen screen;
    Editor e(screen, {0, 0});
    // the global area: its panels around its center; the scripts' panels are theirs, not its
    CHECK(e.global->center() == e.documents);
    CHECK((e.global->panelIds() == std::vector<std::string>{"files", "log"}) || (e.global->panelIds() == std::vector<std::string>{"log", "files"}));
    CHECK(e.script->panelIds().size() == 2);
    CHECK(e.global->tabsOf("files")->mapToRoot({}).x < e.documents->mapToRoot({}).x);
    CHECK(e.global->tabsOf("log")->mapToRoot({}).y > e.documents->mapToRoot({}).y);
    const std::string saved = e.global->saveLayout();
    CHECK(saved.find("\"center\":true") != std::string::npos);

    // a script's panel dragged over a global stack: no place for it there; it stays floating, in its own group
    DockTabs& files = *e.global->tabsOf("files");
    const Point overFiles = files.mapToRoot(files.guide(DockSide::Center).center());
    screen.drag(*e.window, panelTab(screen, *e.script, "palette one"), overFiles);
    CHECK(e.script->tabsOf("palette one")->area()->floating() && e.global->tabsOf("palette one") == nullptr);
    CHECK(e.global->panelIds().size() == 2);

    // a global panel over the major tabs: on the center's End guide, it docks at their end; its stack goes beside them
    const Point end = e.documents->mapToRoot(DockArea::guide(*e.documents, DockSide::End).center());
    screen.drag(*e.window, panelTab(screen, *e.global, "files"), end);
    screen.layout();
    DockTabs* moved = e.global->tabsOf("files");
    CHECK(moved && moved->area() == e.global && moved->mapToRoot({}).x > e.documents->mapToRoot({}).x);
    // and the major tabs show the script's panels still, the global ones whichever is shown
    e.documents->setActive(1);
    CHECK(e.global->tabsOf("files")->visibleInTree() && !e.script->visibleInTree());
}

TEST(globalPanelsGoToAnotherWindowWhenTheirsCloses) {
    Screen screen;
    Editor e(screen, {0, 0});
    // a script's tab torn off: its window gets a global area of the same group around its major tabs
    screen.drag(*e.window, majorTab(screen, *e.documents, 1), {600, 1200});
    CHECK(screen.all.size() == 2);
    Screen::Win& second = *screen.all.front();
    auto* frame = dynamic_cast<WindowFrame*>(second.root->content());
    auto* area = frame ? dynamic_cast<DockArea*>(frame->content()) : nullptr;
    CHECK(area && area->scope() == DockScope::Global && dynamic_cast<MajorTabs*>(area->center()));
    CHECK(area->panelIds().size() == 2);        // the group's: the first window's global panels

    // the log dragged there, onto the side of its major tabs
    screen.layout();
    const Point side = area->center()->mapToRoot(DockArea::guide(*area->center(), DockSide::Bottom).center()) + second.position;
    screen.drag(*e.window, panelTab(screen, *e.global, "log"), side);
    CHECK(e.global->tabsOf("log")->area() == area);

    // the first window closes: its global panels go to the second
    e.window->host.closeWindow();
    screen.closeWindows();
    CHECK(screen.all.size() == 1);
    CHECK(area->tabsOf("files") && area->tabsOf("files")->area() == area && area->tabsOf("log")->area() == area);
}

TEST(aWindowsAreaWithItsCenterIsSavedAndRestored) {
    UiRoot root(tests::testContext());
    root.setSize({800, 600});
    auto outer = std::make_unique<DockArea>(DockScope::Global);
    DockArea& area = *outer;
    auto middle = std::make_unique<Widget>();
    Widget* center = middle.get();
    area.setCenter(std::move(middle));
    area.addPanel(globalPanel("files"), nullptr, DockSide::Start, 0.2f);
    area.addPanel(globalPanel("log"), nullptr, DockSide::Bottom, 0.3f);
    root.setContent(std::move(outer));
    root.layout();
    const std::string saved = area.saveLayout();
    // another arrangement, then the saved one again: the center where it was
    CHECK(area.restoreLayout(R"({"split":"horizontal","panes":[{"share":1,"center":true},{"share":1,"tabs":["files","log"]}]})"));
    root.layout();
    CHECK(area.tabsOf("files") == area.tabsOf("log") && area.center() == center);
    CHECK(area.restoreLayout(saved));
    root.layout();
    CHECK(area.saveLayout() == saved && area.center() == center);
    // a layout without the center: it is put first, the layout beside it
    CHECK(area.restoreLayout(R"({"tabs":["files","log"]})"));
    root.layout();
    CHECK(area.center() == center && center->root() == &root && center->mapToRoot({}).x < area.tabsOf("files")->mapToRoot({}).x);
}

namespace {

// The documents and global panels of an Editor, made again by their ids.
WorkspaceFactory editorFactory() {
    WorkspaceFactory factory;
    factory.title = "Editor";
    factory.document = [](const std::string& id) -> std::optional<WorkspaceDocument> {
        if (id == "missing")
            return std::nullopt;
        auto area = std::make_unique<DockArea>();
        DockTabs& graph = area->addPanel(panel("graph " + id));
        area->addPanel(panel("palette " + id), &graph, DockSide::Start, 0.3f);
        return WorkspaceDocument{id, std::move(area)};
    };
    factory.panel = [](const std::string& id) -> std::optional<DockPanel> {
        if (id == "files" || id == "log")
            return globalPanel(id);
        return std::nullopt;
    };
    return factory;
}

} // namespace

TEST(aWorkspaceIsSavedAndRestored) {
    std::string saved;
    {
        Screen screen;
        Editor e(screen, {0, 0});
        e.documents->setTabId(0, "one");
        e.documents->setTabId(1, "two");
        // a script's panel floating; the second script in a window of its own; the log floating
        screen.drag(*e.window, panelTab(screen, *e.script, "palette one"), {1500, 200});
        screen.layout();
        screen.drag(*e.window, majorTab(screen, *e.documents, 1), {600, 1200});
        screen.layout();
        screen.drag(*e.window, panelTab(screen, *e.global, "log"), {1500, 900});
        screen.layout();
        CHECK(screen.all.size() == 4);
        saved = saveWorkspace(screen);
    }
    CHECK(saved.find("\"id\":\"one\"") != std::string::npos && saved.find("\"id\":\"two\"") != std::string::npos);

    // made again from their ids, each where it was: saved again, the same
    Screen screen;
    CHECK(restoreWorkspace(screen, saved, editorFactory()));
    screen.layout();
    CHECK(screen.all.size() == 4);
    CHECK(saveWorkspace(screen) == saved);
    // the first window: script one, its palette floating above it; the files beside its scripts
    const std::vector<UiRoot*> roots = screen.windows();
    auto* frame = dynamic_cast<WindowFrame*>(roots[0]->content());
    auto* global = frame ? dynamic_cast<DockArea*>(frame->content()) : nullptr;
    CHECK(global && global->scope() == DockScope::Global && global->tabsOf("files") && global->tabsOf("files")->area() == global);
    auto* tabs = global ? dynamic_cast<MajorTabs*>(global->center()) : nullptr;
    CHECK(tabs && tabs->count() == 1 && tabs->tabId(0) == "one");
    CHECK(global->tabsOf("log") && global->tabsOf("log")->area()->floating());
    CHECK(screen.find(*roots[1])->owner == roots[0]);      // the palette's window
}

TEST(aWorkspaceThatCannotBeMadeOpensNothing) {
    Screen screen;
    std::string error;
    CHECK(!restoreWorkspace(screen, "not json", editorFactory(), &error) && !error.empty());
    CHECK(!restoreWorkspace(screen, R"({"windows":[{"tabs":[{"id":"missing"}]}]})", editorFactory(), &error));
    CHECK(screen.all.empty());
    // a document left out: the others are restored
    CHECK(restoreWorkspace(screen, R"({"windows":[{"position":[10,20],"size":[800,600],"tabs":[{"id":"missing"},{"id":"three"}]}]})",
                           editorFactory()));
    CHECK(screen.all.size() == 1 && screen.all.front()->position.x == 10);
    auto* frame = dynamic_cast<WindowFrame*>(screen.all.front()->root->content());
    auto* tabs = frame ? dynamic_cast<MajorTabs*>(frame->content()) : nullptr;
    CHECK(tabs && tabs->count() == 1 && tabs->tabId(0) == "three");
}

TEST(whereWindowsAreNotPlacedAPanelIsDraggedInItsWindowOnly) {
    Screen screen;
    screen.places = false;
    Tools t(screen, {0, 0});

    // out of its tab bar, into the graph's stack: no window while it is dragged; on a guide there, it docks
    const Point tab = panelTab(screen, *t.area, "palette");
    screen.press(*t.window, tab);
    screen.moveTo(*t.window, {tab.x + 10, tab.y});
    screen.moveTo(*t.window, t.graph->mapToRoot({60, 200}));
    CHECK(screen.all.size() == 1);
    const Point end = t.graph->mapToRoot(t.graph->guide(DockSide::End).center());
    screen.moveTo(*t.window, end);
    screen.release(*t.window, end);
    screen.closeWindows();
    screen.layout();
    CHECK(screen.all.size() == 1 && t.area->tabsOf("palette")->mapToRoot({}).x > t.graph->mapToRoot({}).x);

    // let go out of its window: a window of its own, where the system puts it; its title the system's to move it by
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2 && t.area->tabsOf("palette")->area()->floating() && !screen.preview);
    screen.layout();
    Screen::Win& floating = *screen.all.front();
    DockTabs& stack = *t.area->tabsOf("palette");
    const Widget& only = *stack.children()[0]->children()[0];
    const Point title = only.mapToRoot({only.size().width + 10, only.size().height / 2});
    CHECK(floating.root->windowHitTest(title) == platform::HitArea::Caption);

    // its only tab dragged out of it: the window does not follow the mouse, and stays as it is
    const Point before = floating.position;
    const Point floatingTab = panelTab(screen, *t.area, "palette");
    screen.drag(floating, floatingTab, {floatingTab.x + 300, floatingTab.y + 300});
    CHECK(floating.position.x == before.x && floating.position.y == before.y && floating.opacity == 1);
    CHECK(screen.all.size() == 2 && t.area->tabsOf("palette")->area()->floating());

    // The dock command returns the single-panel floating window.
    screen.layout();
    stack.area()->toggleFloating("palette");
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && t.area->tabsOf("palette")->area() == t.area);
}

TEST(whereTheSystemCarriesDragsAPanelGoesIntoAnotherWindow) {
    // the window buttons at the end of the bars (Windows, Linux) and at their start (macOS)
    for (const bool atStart : {false, true}) {
        Screen screen;
        screen.context.theme.frame.buttonsAtStart = atStart;
        screen.places = false;
        Tools t(screen, {0, 0});
        // the palette in a window of its own (let go out of its window)
        screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
        CHECK(screen.all.size() == 2);
        Screen::Win& floating = *screen.all.front();
        screen.layout();

        // the graph's tab out of its window: the system's drag now, nothing floats yet
        screen.carries = true;
        const Point tab = panelTab(screen, *t.area, "graph");
        screen.press(*t.window, tab);
        screen.moveTo(*t.window, {tab.x + 10, tab.y});
        screen.moveTo(*t.window, {tab.x + 900, tab.y + 900});
        CHECK(screen.systemDrags == 1 && screen.systemDrag && screen.all.size() == 2);

        // over the floating window's stack (on the palette's tab: the window's buttons may be first on its bar, on macOS),
        // let go there: in it, by the palette
        // Stay on the tab, away from the top-edge guide drawn over the title.
        const Point onBar = panelTab(screen, *t.area, "palette") - floating.position + Point{0, -9};
        screen.systemDrag->moved(floating.root.get(), onBar);
        const DockingHost::SystemDrag drag = *std::exchange(screen.systemDrag, std::nullopt);
        drag.ended(floating.root.get(), onBar);
        screen.closeWindows();
        screen.layout();
        CHECK(t.area->tabsOf("graph") && t.area->tabsOf("graph") == t.area->tabsOf("palette"));
        if (!t.area->tabsOf("graph") || !t.area->tabsOf("graph")->area()->floating()) {
            CHECK(false);       // (not where it was let go: what follows has nothing to drag)
            continue;
        }

        // dragged out of that window and let go elsewhere (no window of the application): a window of its own
        const Point again = panelTab(screen, *t.area, "graph");
        screen.press(floating, again);
        screen.moveTo(floating, {again.x + 10, again.y});
        screen.moveTo(floating, {again.x + 900, again.y + 900});
        CHECK(screen.systemDrags == 2 && screen.systemDrag);
        const DockingHost::SystemDrag away = *std::exchange(screen.systemDrag, std::nullopt);
        away.moved(nullptr, {});
        away.ended(nullptr, {});
        screen.closeWindows();
        screen.layout();
        CHECK(screen.all.size() == 3 && t.area->tabsOf("graph") != t.area->tabsOf("palette"));
        // (the window it came from takes the mouse again: nothing held it)
        screen.moveTo(floating, {1210, 310});
        CHECK(floating.root->widgetAt({10, 10}) != nullptr);
    }
}

TEST(theSystemCarriesTheLastMajorTabBackToAnotherStrip) {
    Screen screen;
    screen.places = false;
    screen.carries = true;
    Documents a(screen, {0, 0}, {"one"});
    Documents b(screen, {1000, 0}, {"two"});
    const Point from = majorTab(screen, *a.tabs, 0);
    screen.press(*a.window, from);
    screen.moveTo(*a.window, from + Point{12, 0});
    CHECK(screen.systemDrag.has_value());
    if (!screen.systemDrag)
        return;
    const auto drag = *std::exchange(screen.systemDrag, std::nullopt);
    const Point at = majorTab(screen, *b.tabs, 0) - b.window->position;
    drag.moved(b.window->root.get(), at);
    drag.ended(b.window->root.get(), at);
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && b.tabs->count() == 2 && screen.captures == 0);
}

TEST(theSystemCarriesAMajorWindowByItsStrip) {
    Screen screen;
    screen.places = false;
    screen.carries = true;
    Documents a(screen, {0, 0}, {"one", "two"});
    Documents b(screen, {1000, 0}, {"three"});
    a.tabs->setActive(1);
    auto& strip = *stripOf(*a.tabs);
    const Point title = strip.mapToRoot({strip.size().width - 30, strip.size().height / 2});
    CHECK(a.window->root->windowHitTest(title) == platform::HitArea::DockCaption);
    screen.press(*a.window, title);
    screen.moveTo(*a.window, title + Point{12, 0});
    screen.release(*a.window, title + Point{12, 0});
    CHECK(!screen.systemDrag);
    a.window->root->dispatch(platform::KeyChanged{1, platform::Key::Shift, platform::KeyModifiers::Shift, true});
    screen.press(*a.window, title);
    screen.moveTo(*a.window, title + Point{12, 0});
    CHECK(screen.systemDrag);
    if (!screen.systemDrag)
        return;
    const auto drag = *std::exchange(screen.systemDrag, std::nullopt);
    const Point drop = majorTab(screen, *b.tabs, 0) - b.window->position;
    drag.moved(b.window->root.get(), drop);
    drag.ended(b.window->root.get(), drop);
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && b.tabs->count() == 3 && screen.captures == 0);
    CHECK(b.tabs->title(b.tabs->active()).source == "two");
}

TEST(whereWindowsAreNotPlacedAMajorTabOpensAWindowOfItsOwn) {
    Screen screen;
    screen.places = false;
    Documents a(screen, {0, 0}, {"one", "two"});
    Documents b(screen, {1000, 0}, {"three"});

    // over the other window's strip (not known where it is): let go, a window of its own; no outline while dragged
    const Point from = majorTab(screen, *a.tabs, 1);
    const Point onto = majorTab(screen, *b.tabs, 0);
    screen.press(*a.window, from);
    screen.moveTo(*a.window, {from.x + 10, from.y});
    screen.moveTo(*a.window, onto);
    CHECK(!screen.preview);
    screen.release(*a.window, onto);
    screen.closeWindows();
    CHECK((titles(*b.tabs) == std::vector<std::string>{"three"}) && screen.all.size() == 3);
    CHECK((titles(*a.tabs) == std::vector<std::string>{"one"}));

    // along its strip it still moves; the only tab of a window does not drag the window
    screen.layout();
    const Point at = a.window->position;
    screen.drag(*a.window, majorTab(screen, *a.tabs, 0), {300, 400});
    CHECK(a.window->position.x == at.x && a.window->position.y == at.y && a.window->opacity == 1 && a.tabs->count() == 1);
}

namespace {

// A window: the graph, and at its start a stack of two (palette shown, inspector), wide enough for a title after them.
struct Grouped {
    DockArea* area = nullptr;
    DockTabs* graph = nullptr;
    DockTabs* tools = nullptr;
    Screen::Win* window = nullptr;

    Grouped(Screen& screen) {
        auto a = std::make_unique<DockArea>();
        area = a.get();
        graph = &area->addPanel(panel("graph"));
        tools = &area->addPanel(panel("palette"), graph, DockSide::Start, 0.5f);
        area->addPanel(panel("inspector"), tools);
        tools->setActive(0);
        window = &screen.open(std::move(a), {0, 0}, {1000, 700});
    }
};

// The title of a stack: its tab bar after its last tab, on the screen.
Point titleOf(const Screen& screen, const DockTabs& tabs) {
    const Widget& last = *tabs.children()[0]->children().back();
    return last.mapToRoot({last.size().width + 20, last.size().height / 2}) + screen.windowPosition(*tabs.root());
}

} // namespace

TEST(aStacksTitleFloatsAndDocksItsGroup) {
    Screen screen;
    Grouped g(screen);

    // its title dragged down out of it: the whole group floats at once, in one stack, the tab it showed shown
    const Point title = titleOf(screen, *g.tools);
    const Point grab = g.tools->mapFromRoot(title - g.window->position);
    screen.press(*g.window, title);
    screen.moveTo(*g.window, {title.x + 10, title.y});
    screen.moveTo(*g.window, {title.x + 10, title.y + 200});
    CHECK(screen.all.size() == 2);
    DockTabs* floated = g.area->tabsOf("palette");
    CHECK(floated && floated == g.area->tabsOf("inspector") && floated->area()->floating());
    CHECK(floated->panelId(floated->active()) == "palette");
    CHECK(screen.all.front()->opacity < 1);         // following the mouse
    const Point grabbed = screen.toScreen(*floated->root(), floated->mapToRoot(grab));
    CHECK(std::abs(grabbed.x - title.x - 10) < 1 && std::abs(grabbed.y - title.y - 200) < 1);

    // let go on the graph's End guide: the group docks there as it was; its floating window goes
    const Point end = g.graph->mapToRoot(g.graph->guide(DockSide::End).center());
    screen.moveTo(*g.window, end);
    screen.release(*g.window, end);
    screen.closeWindows();
    screen.layout();
    CHECK(screen.all.size() == 1);
    DockTabs* docked = g.area->tabsOf("palette");
    CHECK(docked && docked == g.area->tabsOf("inspector") && docked->area() == g.area && docked != g.graph);
    CHECK(docked->panelId(docked->active()) == "palette" && docked->mapToRoot({}).x > g.graph->mapToRoot({}).x);
}

TEST(whereWindowsAreNotPlacedAStacksTitleFloatsItsGroupOutOfTheWindow) {
    Screen screen;
    screen.places = false;
    Grouped g(screen);
    screen.drag(*g.window, titleOf(screen, *g.tools), {1500, 300});
    CHECK(screen.all.size() == 2);
    DockTabs* floated = g.area->tabsOf("palette");
    CHECK(floated && floated == g.area->tabsOf("inspector") && floated->area()->floating());
}

TEST(theSystemCarriesAFloatingGroupByItsTitle) {
    Screen screen;
    screen.places = false;
    Grouped g(screen);
    screen.drag(*g.window, titleOf(screen, *g.tools), {1500, 300});
    screen.carries = true;
    Screen::Win& floating = *screen.all.front();
    floating.root->setSize({700, 480});
    screen.layout();
    DockTabs* stack = g.area->tabsOf("palette");
    const Point title = titleOf(screen, *stack);
    CHECK(floating.root->windowHitTest(title - floating.position) == platform::HitArea::DockCaption);
    screen.press(floating, title);
    screen.moveTo(floating, title + Point{0, 20});
    screen.release(floating, title + Point{0, 20});
    CHECK(!screen.systemDrag);
    floating.root->dispatch(platform::KeyChanged{1, platform::Key::Shift, platform::KeyModifiers::Shift, true});
    screen.press(floating, title);
    screen.moveTo(floating, title + Point{0, 20});
    CHECK(screen.systemDrag.has_value());
    if (!screen.systemDrag)
        return;
    const auto drag = *std::exchange(screen.systemDrag, std::nullopt);
    const Point at = panelTab(screen, *g.area, "graph") - g.window->position;
    drag.moved(g.window->root.get(), at);
    drag.ended(g.window->root.get(), at);
    screen.closeWindows();
    CHECK(screen.all.size() == 1 && g.area->tabsOf("palette") == g.graph && g.area->tabsOf("inspector") == g.graph);
}

TEST(aFloatingWindowKeepsItsTabBar) {
    Screen screen;
    Tools t(screen, {0, 0});
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    screen.layout();
    DockTabs& floating = *t.area->tabsOf("palette");
    CHECK(floating.area()->floating());
    // Its single tab remains the window title and has no float button.
    floating.setTabBarHidden(true);
    CHECK(!floating.tabBarHidden() && floating.children()[1]->children().empty());
}

// ---- dragging something (DragDrop.hpp) from a widget of one window to a widget of another ----

namespace {

// Pressed and moved, it drags "A".
class DragSource final : public Widget {
public:
    std::vector<DropAction> finished;

protected:
    void onMouse(MouseEvent& e) override {
        e.handled = true;
        if (e.type == MouseEventType::Press)
            pressed_ = true;
        else if (e.type == MouseEventType::Release)
            pressed_ = false;
        else if (e.type == MouseEventType::Move && std::exchange(pressed_, false))
            root()->startDrag({.data = {"test/name", "A"}, .finished = [this](DropAction a) { finished.push_back(a); }});
    }

private:
    bool pressed_ = false;
};

class DropTarget final : public Widget {
public:
    std::vector<std::string> dropped;
    Point droppedAt;
    bool over = false;

protected:
    DropAction onDragOver(const DragEvent&) override {
        over = true;
        return DropAction::Copy;
    }
    void onDragLeave() override { over = false; }
    DropAction onDrop(const DragEvent& e) override {
        dropped.push_back(e.data.content);
        droppedAt = mapToRoot(e.position);
        return DropAction::Copy;
    }
};

struct TwoWindows {
    Screen screen;
    DragSource* source;
    DropTarget* target;
    Screen::Win* from;
    Screen::Win* to;
    TwoWindows() {
        auto s = std::make_unique<DragSource>();
        source = s.get();
        from = &screen.open(std::move(s), {0, 0}, {300, 200});
        auto t = std::make_unique<DropTarget>();
        target = t.get();
        to = &screen.open(std::move(t), {400, 0}, {300, 200});
    }
};

} // namespace

TEST(somethingIsDraggedFromOneWindowToAnother) {
    TwoWindows t;
    t.screen.press(*t.from, {50, 100});
    t.screen.moveTo(*t.from, {60, 100});
    CHECK(t.from->root->dragging() && t.screen.captures == 1);
    t.screen.moveTo(*t.from, {350, 100});           // between them
    CHECK(!t.target->over && t.from->host.cursor == platform::Cursor::NotAllowed);
    t.screen.moveTo(*t.from, {450, 100});
    CHECK(t.target->over && t.from->host.cursor == platform::Cursor::DragCopy);
    t.screen.release(*t.from, {470, 120});
    CHECK((t.target->dropped == std::vector<std::string>{"A"}) && t.target->droppedAt == Point{70, 120});
    CHECK(!t.target->over && t.screen.captures == 0);
    CHECK((t.source->finished == std::vector<DropAction>{DropAction::Copy}));
}

TEST(neighbouringDockPanesResizeBehindTheMovingPanel) {
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0});
    UiRoot& root = *t.window->root;
    const float narrow = t.graph->size().width;
    t.area->toggleFloating("palette");
    root.layout();
    CHECK(std::abs(t.graph->size().width - narrow) < 1);
    tests::advance(std::chrono::milliseconds(60));
    root.layout();
    const float growing = t.graph->size().width;
    tests::advance(std::chrono::milliseconds(150));
    root.layout();
    const float mid = t.graph->size().width;
    tests::advance(std::chrono::seconds(1));
    root.layout();
    const float wide = t.graph->size().width;
    CHECK(narrow < growing && growing < mid && mid < wide);
    CHECK(growing - narrow < (wide - narrow) * 0.25f);
    t.area->tabsOf("palette")->area()->toggleFloating("palette");
    root.layout();
    CHECK(std::abs(t.graph->size().width - wide) < 1);
    tests::advance(std::chrono::milliseconds(60));
    root.layout();
    CHECK(narrow < t.graph->size().width && t.graph->size().width < wide);
    tests::advance(std::chrono::seconds(1));
    root.layout();
    CHECK(std::abs(t.graph->size().width - narrow) < 1);
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(closingAndShowingASidePanelAnimatesBothNeighbouringRows) {
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0});
    UiRoot& root = *t.window->root;
    auto& bottom = t.area->addPanel(panel("lower"), t.graph, DockSide::Bottom);
    root.layout();
    tests::advance(std::chrono::seconds(1));
    root.layout();
    const float narrow = t.graph->size().width;
    std::optional<DockPanel> hidden;
    t.area->setOnPanelClosed([&](DockPanel p) { hidden = std::move(p); });
    t.area->closePanel("palette");
    root.layout();
    CHECK(hidden.has_value() && t.graph->size().width == narrow);
    tests::advance(std::chrono::milliseconds(130));
    root.layout();
    const float expanding = t.graph->size().width;
    CHECK(bottom.size().width == expanding);
    tests::advance(std::chrono::seconds(1));
    root.layout();
    const float wide = t.graph->size().width;
    CHECK(narrow < expanding && expanding < wide);
    auto& restored = t.area->addPanel(std::move(*hidden), nullptr, DockSide::Start, 0.3f);
    root.layout();
    CHECK(t.graph->size().width == wide && restored.size().width == 0);
    tests::advance(std::chrono::milliseconds(150));
    root.layout();
    const float shrinking = t.graph->size().width;
    CHECK(narrow < shrinking && shrinking < wide && bottom.size().width == shrinking);
    CHECK(restored.size().width > 0);
    tests::advance(std::chrono::seconds(1));
    root.layout();
    CHECK(std::abs(t.graph->size().width - narrow) < 1);
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(aDockedTabFadesThePageItCoversWithoutKeepingItInteractive) {
    struct Page : Widget {
        explicit Page(int& sequence) : sequence(sequence) {}
        int& sequence;
        int lastPaint = 0;
        void paint(PaintContext&) override { lastPaint = ++sequence; }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0});
    int sequence = 0;
    auto page = std::make_unique<Page>(sequence);
    Page& background = *page;
    t.area->addPanel({"background", LocalizedText("Background"), std::move(page)}, t.graph);
    auto moving = std::make_unique<Page>(sequence);
    Page& foreground = *moving;
    t.area->addPanel({"moving", LocalizedText("Moving"), std::move(moving)}, t.graph);
    t.area->toggleFloating("moving");
    tests::advance(std::chrono::seconds(1));
    paint::DrawList list;
    t.window->root->paint(list);
    CHECK(background.visible() && background.lastPaint > 0);
    t.area->tabsOf("moving")->area()->toggleFloating("moving");
    const int before = background.lastPaint;
    t.window->root->paint(list);
    CHECK(!background.visible() && background.lastPaint > before);
    CHECK(foreground.lastPaint < background.lastPaint);
    CHECK(t.window->root->widgetAt(foreground.mapToRoot({10, 10})) == &foreground);
    CHECK(!t.window->root->needsPaint());
    background.invalidatePaint();
    CHECK(t.window->root->needsPaint());
    tests::advance(screen.context.theme.dock.landing / 4);
    t.window->root->paint(list);
    const int during = background.lastPaint;
    tests::advance(screen.context.theme.dock.landing / 4);
    t.window->root->paint(list);
    CHECK(foreground.lastPaint > background.lastPaint && background.lastPaint == during);
    background.invalidatePaint();
    CHECK(!t.window->root->needsPaint());
    tests::advance(std::chrono::seconds(1));
    t.window->root->paint(list);
    CHECK(background.lastPaint == during);
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(aLiveChartOnAnInactiveTabOnlyRequestsPaintWhenShown) {
    struct ChartProbe : LineChart {
        std::size_t paintedSamples = 0;
        LineSeries& samples = addSeries({.name = "live"});
        void paint(PaintContext& context) override {
            LineChart::paint(context);
            paintedSamples = samples.data().size();
        }
    };
    UiRoot root(tests::testContext());
    root.setSize({600, 400});
    auto tabs = std::make_unique<DockTabs>();
    DockTabs& stack = *tabs;
    auto page = std::make_unique<Widget>();
    auto& chart = page->add(std::make_unique<ChartProbe>());
    stack.add({"live", LocalizedText("Live"), std::move(page)});
    stack.add(panel("active"));
    root.setContent(std::move(tabs));
    paint::DrawList list;
    root.paint(list);
    for (int i = 0; i < 100; ++i)
        chart.samples.append(i, i);
    CHECK(!root.needsPaint() && !root.needsLayout() && chart.paintedSamples == 0);
    stack.setActive(0);
    CHECK(root.needsPaint() || root.needsLayout());
    root.paint(list);
    CHECK(chart.paintedSamples == 100 && chart.samples.data().y(99) == 99);
    chart.samples.append(100, 100);
    CHECK(root.needsPaint());
}

TEST(aChartReplaysItsEntranceWhenItsPanelFloatsOrLands) {
    struct TestGauge : Gauge {
        using Chart::entranceProgress;
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0});
    auto content = std::make_unique<Widget>();
    Widget& container = *content;
    auto& gauge = container.add(std::make_unique<TestGauge>());
    auto& hidden = container.add(std::make_unique<TestGauge>());
    hidden.setVisible(false);
    t.area->addPanel({"meter", LocalizedText("Meter"), std::move(content)}, t.graph);
    paint::DrawList list;
    const auto checkReady = [&] {
        gauge.root()->paint(list);
        CHECK(gauge.entranceProgress() == 1);
    };
    gauge.root()->paint(list);
    CHECK(gauge.entranceProgress() == 0);
    container.setVisible(false);
    gauge.setVisible(false);
    gauge.setVisible(true);
    tests::advance(std::chrono::seconds(2));
    container.setVisible(true);
    checkReady();
    t.area->toggleFloating("meter");
    CHECK(gauge.root() != t.window->root.get());
    gauge.root()->paint(list);
    CHECK(gauge.entranceProgress() == 0 && hidden.entranceProgress() == 1);
    tests::advance(gauge.entranceDuration());
    checkReady();
    t.area->tabsOf("meter")->area()->toggleFloating("meter");
    CHECK(gauge.root() == t.window->root.get());
    gauge.root()->paint(list);
    CHECK(gauge.entranceProgress() == 0 && hidden.entranceProgress() == 1);
    const Duration landing = screen.context.theme.dock.landing;
    const Duration delay = landing * 2 / 3 * 55 / 100;
    const Duration contentDuration = std::max(landing - delay, gauge.entranceDuration() * 3 / 4);
    tests::advance(delay / 2);
    gauge.root()->paint(list);
    CHECK(gauge.entranceProgress() == 0 && hidden.entranceProgress() == 1);
    tests::advance(delay - delay / 2 + contentDuration / 2);
    CHECK(std::abs(gauge.entranceProgress() - 0.5f) < 0.01f);
    tests::advance(contentDuration - contentDuration / 2);
    checkReady();
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(reselectingAChartTabShowsThePlotImmediately) {
    struct TestLine : LineChart {
        using Chart::entranceProgress;
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    Tools t(screen, {0, 0});
    auto line = std::make_unique<TestLine>();
    auto& chart = *line;
    auto& series = chart.addSeries({.name = "CPU"});
    series.append(0, 1);
    series.append(1, 2);
    t.area->addPanel({"measures", LocalizedText("Measures"), std::move(line)}, t.graph);
    paint::DrawList list;
    const auto clickTab = [&](const char* id) {
        const Point at = panelTab(screen, *t.area, id);
        screen.press(*t.window, at);
        screen.release(*t.window, at);
        t.window->root->paint(list);
    };
    t.window->root->paint(list);
    tests::advance(std::chrono::seconds(3));
    clickTab("graph");
    CHECK(!chart.visibleInTree());
    tests::advance(std::chrono::seconds(3));
    clickTab("measures");
    CHECK(chart.visibleInTree() && chart.entranceProgress() == 1);
    tests::advance(std::chrono::milliseconds(100));
    t.window->root->paint(list);
    CHECK(chart.entranceProgress() == 1);
    clickTab("measures");
    chart.playEntrance();
    t.window->root->paint(list);
    CHECK(chart.entranceProgress() == 0);
    tests::advance(std::chrono::seconds(3));
    t.window->root->paint(list);
    CHECK(chart.entranceProgress() == 1);
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(aWindowThatClosesDuringADragIsLeftOut) {
    TwoWindows t;
    t.screen.press(*t.from, {50, 100});
    t.screen.moveTo(*t.from, {60, 100});
    t.screen.moveTo(*t.from, {450, 100});
    CHECK(t.target->over);
    t.screen.closeWindow(*t.to->root);
    t.screen.closeWindows();
    t.screen.moveTo(*t.from, {450, 110});
    t.screen.release(*t.from, {450, 110});
    CHECK((t.source->finished == std::vector<DropAction>{DropAction::None}));
}

TEST(whereTheSystemCarriesDragsSomethingGoesIntoAnotherWindow) {
    TwoWindows t;
    t.screen.places = false;
    t.screen.carries = true;
    t.screen.press(*t.from, {50, 100});
    t.screen.moveTo(*t.from, {60, 100});
    t.screen.moveTo(*t.from, {350, 100});           // out of its window: the system's
    CHECK(t.screen.systemDrag.has_value());
    if (!t.screen.systemDrag)
        return;
    const DockingHost::SystemDrag drag = *t.screen.systemDrag;
    drag.moved(t.to->root.get(), {50, 100});
    CHECK(t.target->over && t.from->host.cursor == platform::Cursor::DragCopy);
    drag.moved(nullptr, {});
    CHECK(!t.target->over && t.from->host.cursor == platform::Cursor::NotAllowed);
    drag.ended(t.to->root.get(), {60, 110});
    CHECK((t.target->dropped == std::vector<std::string>{"A"}) && t.target->droppedAt == Point{60, 110});
    CHECK((t.source->finished == std::vector<DropAction>{DropAction::Copy}));
    CHECK(!t.from->root->dragging() && t.screen.captures == 0);
}

TEST(aMergedTabLandsWhileTheDestinationStackStaysPut) {
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    screen.context.theme.dock.variedArrivals = false;
    struct Marker final : Widget {
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {60, 70, -2}, .halfSize = {14, 11, 2}, .color = {1, 0, 1, 1}, .shadow = 0});
        }
    };
    Tools t(screen, {0, 0}, {"palette", LocalizedText("palette"), std::make_unique<Marker>()});
    screen.layout();
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    Screen::Win& floating = *screen.all.front();
    tests::advance(std::chrono::milliseconds(2000));
    screen.layout();
    DockTabs& stack = *t.area->tabsOf("palette");
    const Widget& tab = *stack.children()[0]->children()[0];
    const Point title = tab.mapToRoot({tab.size().width + 15, tab.size().height / 2}) + floating.position;
    screen.press(floating, title);
    screen.moveTo(floating, {title.x + 10, title.y});
    const Point graphMiddle = t.graph->mapToRoot(t.graph->guide(DockSide::Center).center()) + t.window->position;
    screen.moveTo(floating, graphMiddle);
    const Point previousTab = tab.mapToRoot({}) + floating.position - t.window->position;
    screen.release(floating, graphMiddle);
    screen.closeWindows();
    screen.layout();
    paint::DrawList list;
    const auto marker = [&] {
        return std::any_of(list.sceneVertices.begin(), list.sceneVertices.end(), [](const paint::SceneVertex& v) {
            return (v.color & 0x00ffffffu) == (paint::packColor({1, 0, 1, 1}) & 0x00ffffffu) && (v.color >> 24) > 0;
        });
    };
    t.window->root->paint(list);
    CHECK(!marker());
    const auto slab = list.sceneVertices.front();
    const auto arrival = t.graph->tabArrival(t.graph->active());
    CHECK(arrival && arrival->progress == 0 && arrival->opacity < 0.3f && arrival->from);
    if (arrival && arrival->from) {
        CHECK(std::abs(arrival->from->x - previousTab.x) < 1);
        CHECK(std::abs(arrival->from->y - previousTab.y) < 1);
    }
    tests::advance(screen.context.theme.dock.landing / 2);
    t.window->root->paint(list);
    const auto halfway = t.graph->tabArrival(t.graph->active());
    CHECK(halfway && halfway->progress > 0 && halfway->opacity == 1);
    CHECK(marker());
    const auto foreground = list.foregroundStart;
    CHECK(foreground < list.commands.size());
    const auto landedSlab = list.sceneVertices.front();
    CHECK(std::equal(slab.center, slab.center + 3, landedSlab.center));
    CHECK(std::equal(slab.halfSize, slab.halfSize + 3, landedSlab.halfSize));
    tests::advance(screen.context.theme.dock.landing);
    t.window->root->paint(list);
    CHECK(marker() && !t.graph->tabArrival(t.graph->active()));
    tests::testScheduler().setAnimationsEnabled(false);
}

namespace {

// Exercise the same float/dock commands exposed by the tab menu.
void floatAndDockBack(Screen& screen, DockArea& area, const std::string& id) {
    screen.layout();
    area.toggleFloating(id);
    screen.closeWindows();
    screen.layout();
    area.tabsOf(id)->area()->toggleFloating(id);
    screen.closeWindows();
    screen.layout();
}

} // namespace

TEST(aDockedStackLeadsItsTabAndContentByTwoShortIntervals) {
    struct Page : Widget {
        int frames = 0;
        void paint(PaintContext&) override { ++frames; }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    auto made = std::make_unique<Page>();
    Page& page = *made;
    Tools t(screen, {0, 0}, {"palette", "Palette", std::move(made)});
    t.area->setLandingMotion(LandingMotion::Cascade);
    t.area->toggleFloating("palette");
    tests::advance(std::chrono::seconds(2));
    t.area->tabsOf("palette")->area()->toggleFloating("palette");
    screen.closeWindows();
    auto& stack = *t.area->tabsOf("palette");
    const auto tab = [&] { return stack.tabArrival(stack.active()); };
    paint::DrawList list;
    const int frames = page.frames;
    t.window->root->paint(list);
    CHECK(tab() && tab()->opacity == 0 && page.frames == frames);

    const Duration quarter = Duration(screen.context.theme.dock.landing) / 4;
    tests::advance(quarter);
    t.window->root->paint(list);
    CHECK(tab() && tab()->opacity == 0 && tab()->progress == 0 && page.frames == frames);
    tests::advance(quarter / 3);
    t.window->root->paint(list);
    CHECK(tab() && tab()->progress > 0 && page.frames == frames);
    tests::advance(quarter - quarter / 3);
    t.window->root->paint(list);
    CHECK(tab() && tab()->opacity == 1 && page.frames > frames);

    // The whole group stays above the neighbours while its content finishes.
    tests::advance(quarter);
    t.window->root->paint(list);
    CHECK(!tab() && list.foregroundStart < list.commands.size());
    tests::advance(quarter + std::chrono::milliseconds(1));
    t.window->root->paint(list);
    CHECK(!tab() && list.foregroundStart == std::numeric_limits<std::size_t>::max());
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(restrictedDockingKeepsTheSourcePositionsOfToolbarControls) {
    struct Marker final : Widget {
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {size().width / 2, size().height / 2, 0},
                                       .halfSize = {8, 5, 1}, .color = {1, 0, 1, 1}, .shadow = 0});
        }
    };

    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.places = false;
    screen.carries = true;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {400, 200});
    auto bar = std::make_unique<ToolBar>();
    auto made = std::make_unique<Marker>();
    made->setMinimumSize({30, 30});
    Widget& marker = bar->addWidget(std::move(made));
    auto& source = t.area->addToolBar("toolbar", "Toolbar", std::move(bar));
    source.setTabBarHidden(false);
    t.area->setLandingMotion(LandingMotion::Peel);
    tests::advance(std::chrono::seconds(1));
    screen.layout();

    const auto bounds = [](const Widget& widget) {
        const Size size = widget.size();
        return widget.transformToRoot().map(Rect{0, 0, size.width, size.height});
    };
    const Rect frame = bounds(source);
    const Rect control = bounds(marker);

    const Point from = panelTab(screen, *t.area, "toolbar");
    const Size area = t.area->size();
    const Point to = t.area->mapToRoot({area.width / 2, area.height - 24}) + t.window->position;
    screen.drag(*t.window, from, to);
    CHECK(screen.all.size() == 1 && screen.systemDrags == 0);
    const auto* landed = t.area->tabsOf("toolbar");
    CHECK(landed && landed->root() == t.window->root.get() && bounds(*landed).y > frame.y);
    if (landed) {
        paint::DrawList list;
        std::optional<Point> first;
        const Duration step = std::chrono::milliseconds(2);
        for (Duration elapsed{}; !first && elapsed < screen.context.theme.dock.landing; elapsed += step) {
            t.window->root->paint(list);
            for (std::size_t i = list.foregroundStart; i < list.commands.size() && !first; ++i) {
                const auto& command = list.commands[i];
                if (!command.scene)
                    continue;
                for (std::uint32_t j = command.firstIndex; j < command.firstIndex + command.indexCount; ++j) {
                    const auto& vertex = list.sceneVertices[list.indices[j]];
                    if ((vertex.color & 0x00ffffffu) != (paint::packColor({1, 0, 1, 1}) & 0x00ffffffu) ||
                        (vertex.color >> 24) == 0)
                        continue;
                    const float scale = vertex.eye[2] / (vertex.eye[2] - vertex.center[2]);
                    const Point at{vertex.eye[0] + (vertex.center[0] - vertex.eye[0]) * scale,
                                   vertex.eye[1] + (vertex.center[1] - vertex.eye[1]) * scale};
                    CHECK(command.clip.contains(at));
                    first = at;
                    break;
                }
            }
            tests::advance(step);
        }
        CHECK(first && std::hypot(first->x - control.center().x, first->y - control.center().y) < 24);
    }
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(systemDockingUsesTheLocalDropAndLiftsControlsBeforeTheySettle) {
    struct Marker final : Widget {
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {size().width / 2, size().height / 2, 0},
                                       .halfSize = {8, 5, 1}, .color = {1, 0, 1, 1}, .shadow = 0});
        }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.places = false;
    screen.carries = true;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    screen.context.theme.dock.variedArrivals = false;
    Tools t(screen, {0, 0}, {"palette", "Palette", std::make_unique<Marker>()});
    t.area->toggleFloating("palette");
    DockTabs& floatingStack = *t.area->tabsOf("palette");
    auto& floating = *screen.find(*floatingStack.root());
    const auto depth = [](UiRoot& root) -> std::optional<float> {
        paint::DrawList list;
        root.paint(list);
        const auto marker = std::find_if(list.sceneVertices.begin(), list.sceneVertices.end(), [](const auto& v) {
            return (v.color & 0x00ffffffu) == (paint::packColor({1, 0, 1, 1}) & 0x00ffffffu);
        });
        return marker == list.sceneVertices.end() ? std::nullopt : std::optional<float>{marker->center[2]};
    };

    tests::advance(screen.context.theme.dock.rising / 3);
    const auto rising = depth(*floating.root);
    CHECK(rising && *rising < 0);
    tests::advance(std::chrono::seconds(2));
    screen.layout();

    const Point grab = panelTab(screen, *floatingStack.area(), "palette");
    screen.press(floating, grab);
    screen.moveTo(floating, {grab.x + 10, grab.y});
    screen.moveTo(floating, {grab.x + 900, grab.y + 900});
    CHECK(screen.systemDrag);
    if (auto drag = std::exchange(screen.systemDrag, std::nullopt)) {
        const Point drop = t.graph->mapToRoot(t.graph->guide(DockSide::Center).center());
        drag->moved(t.window->root.get(), drop);
        drag->ended(t.window->root.get(), drop);
        screen.closeWindows();
        const auto arrival = t.graph->tabArrival(t.graph->active());
        CHECK(arrival && arrival->landing == LandingMotion::LiftAndSettle && arrival->localDrop == drop);
        const Duration total = screen.context.theme.dock.landing;
        const Duration delay = total * 2 / 3 * 55 / 100;
        tests::advance(delay + std::chrono::milliseconds(5));
        const auto start = depth(*t.window->root);
        tests::advance((total - delay) / 5);
        const auto high = depth(*t.window->root);
        tests::advance(total);
        const auto settled = depth(*t.window->root);
        CHECK(start && std::abs(*start) < 5 && high && *high > 25 && settled && std::abs(*settled) < 0.01f);
    }
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(dockAndFloatAnimationsKeepTreeRowsTogether) {
    static constexpr Color upper{1, 0, 1, 1}, lower{0, 1, 1, 1};
    struct RowMarker final : Widget {
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {4, 4, 0}, .halfSize = {4, 4, 1}, .color = lower, .shadow = 0});
        }
    };
    struct FileView final : TreeView {
        Widget& child = add(std::make_unique<RowMarker>());
        void arrangeContent(const Rect& content) override {
            TreeView::arrangeContent(content);
            child.arrange({56, 126, 8, 8});
        }
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {60, 30, 0}, .halfSize = {4, 4, 1}, .color = upper, .shadow = 0});
        }
    };

    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0}, {"palette", "Files", std::make_unique<FileView>()});
    t.area->setLandingMotion(LandingMotion::Peel);
    t.area->setRisingMotion(RisingMotion::Pivot);

    const auto checkRows = [&](UiRoot& root, bool expectTilt) {
        paint::DrawList list;
        root.paint(list);
        const auto find = [&](Color c) {
            return std::find_if(list.sceneVertices.begin(), list.sceneVertices.end(), [&](const auto& v) {
                return (v.color & 0x00ffffffu) == (paint::packColor(c) & 0x00ffffffu);
            });
        };
        const auto a = find(upper), b = find(lower);
        CHECK(a != list.sceneVertices.end() && b != list.sceneVertices.end());
        if (a == list.sceneVertices.end() || b == list.sceneVertices.end()) return;
        CHECK((std::abs(a->rotation[1]) > 0.01f) == expectTilt);
        CHECK(std::equal(std::begin(a->rotation), std::end(a->rotation), std::begin(b->rotation)));
        const auto y = [](const auto& v) {
            const float perspective = v.eye[2] / (v.eye[2] - v.center[2]);
            return v.eye[1] + (v.center[1] - v.eye[1]) * perspective;
        };
        CHECK(y(*a) < y(*b));
    };

    t.area->toggleFloating("palette");
    auto* floating = t.area->tabsOf("palette")->area();
    floating->root()->setSize({440, 360});
    screen.layout();
    tests::advance(screen.context.theme.dock.rising / 5);
    checkRows(*floating->root(), true);
    tests::advance(screen.context.theme.dock.rising);
    floating->toggleFloating("palette");
    screen.closeWindows();
    const Duration duration = screen.context.theme.dock.landing;
    tests::advance(duration / 2);
    const auto tab = t.area->tabsOf("palette")->tabArrival(0);
    CHECK(tab && tab->landing == LandingMotion::Peel);
    checkRows(*t.window->root, false);
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(dockingProjectsAControlFromItsOldWindowAcrossDifferentScales) {
    struct Marker final : Widget {
        void paint(PaintContext& context) override {
            context.painter.drawBrick({.center = {size().width / 2, size().height / 2, 0},
                                       .halfSize = {8, 5, 1}, .color = {1, 0, 1, 1}, .shadow = 0});
        }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    screen.context.theme.dock.variedArrivals = false;
    auto item = std::make_unique<Marker>();
    Widget& marker = *item;
    Tools t(screen, {0, 0}, {"palette", "Palette", std::move(item)});
    t.window->screenUnitsPerDip = 1.25f;
    t.area->toggleFloating("palette");
    auto& floating = *screen.find(*marker.root());
    floating.position = {240, 65};
    floating.screenUnitsPerDip = 0.8f;
    floating.root->setSize({375, 240});
    tests::advance(std::chrono::seconds(2));
    screen.layout();
    const Point old = marker.mapToRoot({marker.size().width / 2, marker.size().height / 2});
    const Point source = (screen.toScreen(*floating.root, old) - t.window->position) * (1 / t.window->screenUnitsPerDip);
    t.area->tabsOf("palette")->area()->toggleFloating("palette");
    screen.closeWindows();
    const Duration duration = screen.context.theme.dock.landing;
    tests::advance(duration * 2 / 3 * 55 / 100 + std::chrono::milliseconds(8));
    paint::DrawList list;
    t.window->root->paint(list);
    CHECK(marker.root() == t.window->root.get());
    const Point target = marker.mapToRoot({marker.size().width / 2, marker.size().height / 2});
    CHECK(std::hypot(target.x - source.x, target.y - source.y) > 30);
    const auto vertex = std::find_if(list.sceneVertices.begin(), list.sceneVertices.end(), [](const auto& v) {
        return (v.color & 0x00ffffffu) == (paint::packColor({1, 0, 1, 1}) & 0x00ffffffu) && (v.color >> 24) > 0;
    });
    CHECK(vertex != list.sceneVertices.end());
    if (vertex != list.sceneVertices.end()) {
        const auto& v = *vertex;
        CHECK(v.center[2] > 10);
        const float projection = v.eye[2] / (v.eye[2] - v.center[2]);
        const float x = v.eye[0] + (v.center[0] - v.eye[0]) * projection;
        const float y = v.eye[1] + (v.center[1] - v.eye[1]) * projection;
        CHECK(std::hypot(x - source.x, y - source.y) < 4);
    }
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(aPanelDockedBackByItsCommandGoesWhereItWas) {
    // alone in its stack, at the start of the graph's: there again, a stack of its own, its share kept
    {
        Screen screen;
        Tools t(screen, {0, 0});
        screen.layout();
        const float before = t.area->tabsOf("palette")->size().width;
        floatAndDockBack(screen, *t.area, "palette");
        DockTabs* palette = t.area->tabsOf("palette");
        CHECK(palette && palette != t.graph && palette->count() == 1);
        const auto* split = palette ? dynamic_cast<const DockSplit*>(palette->parent()) : nullptr;
        CHECK(split && split->children().size() == 2 && split->children()[0].get() == palette && split->children()[1].get() == t.graph);
        CHECK(palette && std::abs(palette->size().width - before) < 2);
    }
    // with another panel in its stack, in the middle: in that stack again, where it was among its tabs
    {
        Screen screen;
        Tools t(screen, {0, 0});
        t.area->addPanel(panel("props"), t.area->tabsOf("palette"), DockSide::Center);
        t.area->addPanel(panel("notes"), t.area->tabsOf("palette"), DockSide::Center);
        DockTabs& stack = *t.area->tabsOf("palette");
        CHECK(stack.indexOf("props") == 1u);
        stack.setActive(1);         // (the float button floats the panel shown)
        floatAndDockBack(screen, *t.area, "props");
        CHECK(t.area->tabsOf("props") == &stack && stack.indexOf("props") == 1u && stack.count() == 3);
    }
    // one of three side by side, the others not as their stretches would share them: each as wide as it was again
    {
        Screen screen;
        Tools t(screen, {0, 0});
        t.area->addPanel(panel("props"), t.graph, DockSide::End, 0.2f);
        screen.layout();
        const float palette = t.area->tabsOf("palette")->size().width, graph = t.graph->size().width,
                    props = t.area->tabsOf("props")->size().width;
        floatAndDockBack(screen, *t.area, "props");
        CHECK(t.area->tabsOf("props") && t.area->tabsOf("props")->area() == t.area);
        CHECK(std::abs(t.area->tabsOf("palette")->size().width - palette) < 2 && std::abs(t.graph->size().width - graph) < 2);
        CHECK(t.area->tabsOf("props") && std::abs(t.area->tabsOf("props")->size().width - props) < 2);
    }
}

TEST(aClosedPanelReopensBesideItsSavedNeighbourAfterRestoring) {
    Screen first;
    Tools before(first, {0, 0});
    DockTabs& neighbour = before.area->addPanel(panel("details"), before.graph, DockSide::End);
    DockTabs& hidden = before.area->addPanel(panel("debugger"), &neighbour, DockSide::End, 0.4f);
    hidden.setTabBarHidden(true);
    first.layout();
    const float width = hidden.size().width;
    before.area->closePanel("debugger");
    const std::string saved = before.area->saveLayout();

    Screen second;
    Tools after(second, {0, 0});
    after.area->addPanel(panel("details"), after.graph, DockSide::End);
    CHECK(after.area->restoreLayout(saved));
    CHECK(after.area->hasRememberedPlacement("debugger"));
    DockTabs& reopened = after.area->reopenPanel(panel("debugger"));
    second.layout();
    auto* beside = after.area->tabsOf("details");
    CHECK(beside && &reopened != beside && reopened.parent() == beside->parent());
    CHECK(beside && reopened.mapToRoot({}).x > beside->mapToRoot({}).x);
    CHECK(std::abs(reopened.size().width - width) < 2);
    CHECK(reopened.tabBarHidden());
}

TEST(aFloatedToolbarKeepsItsContentHeightAndRestoresAboveTheCenter) {
    Screen first;
    Tools before(first, {0, 0});
    before.area->setCenterFixed(true);
    auto bar = std::make_unique<ToolBar>();
    auto* toolbar = bar.get();
    before.area->addToolBar("toolbar", "Toolbar", std::move(bar));
    first.layout();
    auto* original = before.area->tabsOf("toolbar");
    auto* split = dynamic_cast<DockSplit*>(original->parent());
    CHECK(split);
    if (split) split->resizePane(*original, 49);
    first.layout();
    const float thickness = toolbar->size().height;
    before.area->toggleFloating("toolbar");
    first.layout();
    auto* floated = before.area->tabsOf("toolbar");
    CHECK(floated && floated->area()->floating());
    CHECK(std::abs(toolbar->size().height - thickness) < 1);
    CHECK(floated && floated->size().height < 100);
    if (!floated || !floated->root()) return;
    const Point drop = before.graph->mapToRoot(before.graph->guide(DockSide::Top).center()) + before.window->position;
    first.drag(*first.find(*floated->root()), panelTab(first, *before.area, "toolbar"), drop);
    first.closeWindows();
    first.layout();
    auto* docked = before.area->tabsOf("toolbar");
    CHECK(docked && docked->parent() == before.graph->parent());
    if (docked) docked->setTabBarHidden(false);
    const std::string saved = before.area->saveLayout();

    Screen second;
    Tools after(second, {0, 0});
    after.area->setCenterFixed(true);
    after.area->addToolBar("toolbar", "Toolbar", std::make_unique<ToolBar>());
    CHECK(after.area->restoreLayout(saved));
    second.layout();
    auto* restored = after.area->tabsOf("toolbar");
    auto* graph = after.area->tabsOf("graph");
    CHECK(restored && graph && restored->parent() == graph->parent());
    CHECK(restored && graph && restored->mapToRoot({}).y < graph->mapToRoot({}).y);
    CHECK(restored && !restored->tabBarHidden());
}

TEST(aPanelDroppedOnAWindowsEdgeGoesAlongAllOfIt) {
    Screen screen;
    Tools t(screen, {0, 0});
    t.area->addPanel(panel("log"), t.graph, DockSide::Bottom, 0.3f);
    screen.layout();
    // the guide at the middle of the window's end edge (the area's coordinates: the area at the window's content)
    const Point area = t.area->mapToRoot({});
    const Point edge{area.x + t.area->size().width - 10 - 14, area.y + t.area->size().height / 2};
    const float width = t.area->tabsOf("log")->size().width;
    screen.drag(*t.window, panelTab(screen, *t.area, "log"), edge + t.window->position);
    // its stack beside all of the rest, at the end: the area's node a split of the rest and it
    DockTabs* log = t.area->tabsOf("log");
    const Widget* top = log ? log->parent() : nullptr;
    CHECK(log && top && top->parent() == t.area && top->children().back().get() == log);
    const float half = (t.area->size().width - t.window->root->context().theme.dock.splitter.thickness) / 2;
    CHECK(log && std::abs(log->size().width - std::min(width, half)) < 1);
    CHECK(t.area->tabsOf("palette") && t.area->tabsOf("palette") != log && t.area->tabsOf("graph") != log);
}

TEST(aTabDraggedAlongItsBarMovesAmongTheOthers) {
    Screen screen;
    Tools t(screen, {0, 0});
    t.area->addPanel(panel("props"), t.graph, DockSide::Center);
    t.area->addPanel(panel("notes"), t.graph, DockSide::Center);
    screen.layout();
    CHECK(t.graph->indexOf("graph") == 0u && t.graph->indexOf("notes") == 2u);
    // the first tab dragged along the bar past the last one's middle: last; nothing floats
    const Point from = panelTab(screen, *t.area, "graph");
    const Widget& last = *t.graph->children()[0]->children()[2];
    const Point to = last.mapToRoot({last.size().width - 4, 10}) + t.window->position;
    screen.drag(*t.window, from, to);
    CHECK(screen.all.size() == 1 && t.graph->count() == 3);
    CHECK(t.graph->indexOf("graph") == 2u && t.graph->indexOf("props") == 0u && t.graph->indexOf("notes") == 1u);
}

namespace {

// The point of `area`'s guide at its bottom edge, in its window.
Point bottomEdge(const DockArea& area) {
    const Point at = area.mapToRoot({});
    return {at.x + area.size().width / 2, at.y + area.size().height - 10 - 14};
}

// The panel `id`'s tab dragged out of its floating window `w`, the system's drag from then on, and let go at `local`
// (`w`'s coordinates).
void systemDropInto(Screen& screen, Screen::Win& w, const DockArea& area, const std::string& id, Point local) {
    const Point tab = panelTab(screen, area, id);
    screen.press(w, tab);
    screen.moveTo(w, {tab.x + 10, tab.y});
    screen.moveTo(w, {tab.x + 900, tab.y + 900});
    CHECK(screen.systemDrag.has_value());
    if (!screen.systemDrag)
        return;
    const DockingHost::SystemDrag drag = *std::exchange(screen.systemDrag, std::nullopt);
    drag.moved(w.root.get(), local);
    drag.ended(w.root.get(), local);
    screen.closeWindows();
    screen.layout();
}

} // namespace

TEST(aPanelDroppedOnTheEdgeOfTheSplitItLeavesGoesAlongAllOfIt) {
    // where windows are not placed, dragged in its window: the split of the palette and it gives way to the palette
    Screen screen;
    screen.places = false;
    Tools t(screen, {0, 0});
    screen.drag(*t.window, panelTab(screen, *t.area, "graph"), bottomEdge(*t.area) + t.window->position);
    DockTabs* graph = t.area->tabsOf("graph");
    const auto* split = graph ? dynamic_cast<const DockSplit*>(graph->parent()) : nullptr;
    CHECK(split && split->parent() == t.area && split->orientation() == Orientation::Vertical);
    CHECK(split && split->children().size() == 2 && split->children().back().get() == graph);
    CHECK(split && split->children().size() == 2 && split->children().front().get() == t.area->tabsOf("palette"));
}

TEST(aFloatingWindowsOnlyPanelDraggedOverItGoesNowhere) {
    Screen screen;
    screen.places = false;
    Tools t(screen, {0, 0});
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    CHECK(screen.all.size() == 2);
    Screen::Win& floating = *screen.all.front();
    DockArea* area = t.area->tabsOf("palette")->area();
    CHECK(area && area->floating());
    if (!area)
        return;

    // the system's drag over its own window's edge, let go there: no guide there, the panel stays as it is
    screen.carries = true;
    systemDropInto(screen, floating, *area, "palette", bottomEdge(*area));
    CHECK(screen.all.size() == 2 && !screen.closing(*floating.root));
    DockTabs* palette = t.area->tabsOf("palette");
    CHECK(palette && palette->area() == area && palette->parent() == area && palette->count() == 1);
}

TEST(aPanelOfAFloatingWindowDroppedOnItsEdgeGoesAlongAllOfIt) {
    Screen screen;
    screen.places = false;
    Tools t(screen, {0, 0});
    screen.drag(*t.window, panelTab(screen, *t.area, "palette"), {1200, 300});
    Screen::Win& floating = *screen.all.front();
    DockArea* area = t.area->tabsOf("palette")->area();
    CHECK(area && area->floating());
    if (!area)
        return;
    // a second panel in it, beside the palette (the window wide enough for their tabs and its buttons)
    area->addPanel(panel("messages"), area->tabsOf("palette"), DockSide::End, 0.5f);
    floating.root->setSize({600, 560});
    screen.layout();

    // the messages' tab by the system's drag onto the window's bottom edge: the window's split gives way to the palette
    screen.carries = true;
    systemDropInto(screen, floating, *area, "messages", bottomEdge(*area));
    CHECK(screen.all.size() == 2 && !screen.closing(*floating.root));
    DockTabs* log = t.area->tabsOf("messages");
    const auto* split = log ? dynamic_cast<const DockSplit*>(log->parent()) : nullptr;
    CHECK(log && log->area() == area);
    CHECK(split && split->parent() == area && split->orientation() == Orientation::Vertical);
    CHECK(split && split->children().size() == 2 && split->children().front().get() == t.area->tabsOf("palette"));
}

TEST(aFloatingPanelCanLandInAnEmptyAreaWithoutACenter) {
    for (const bool systemCarries : {false, true}) {
        Screen screen;
        screen.places = !systemCarries;
        screen.carries = systemCarries;
        Tools tools(screen, {0, 0});
        tools.area->removePanel("palette");
        tools.area->toggleFloating("graph");
        screen.layout();
        CHECK(tools.area->tabsOf("graph")->area() != tools.area);
        auto& floating = *screen.all.front();
        const auto target = tools.area->mapToRoot(DockArea::guide(*tools.area, DockSide::Center).center());
        if (systemCarries) {
            const auto tab = panelTab(screen, *tools.area, "graph");
            screen.press(floating, tab);
            screen.moveTo(floating, {tab.x + 10, tab.y});
            screen.moveTo(floating, {tab.x + 900, tab.y + 900});
            CHECK(screen.systemDrag.has_value());
            if (!screen.systemDrag) continue;
            auto drag = *std::exchange(screen.systemDrag, std::nullopt);
            drag.moved(tools.window->root.get(), target);
            drag.ended(tools.window->root.get(), target);
            screen.closeWindows();
            screen.layout();
        } else {
            screen.drag(floating, panelTab(screen, *tools.area, "graph"), target);
        }
        CHECK(tools.area->tabsOf("graph") && tools.area->tabsOf("graph")->area() == tools.area);
        CHECK(!tools.area->center());
    }
}

TEST(twoToolbarTabAnimationsKeepBothContentHeights) {
    Screen screen;
    tests::testScheduler().setAnimationsEnabled(false);
    auto dock = std::make_unique<DockArea>();
    const auto makeToolbar = [] {
        auto toolbar = std::make_unique<ToolBar>();
        for (int i = 0; i < 3; ++i) {
            auto action = std::make_shared<Action>(LocalizedText("Save"));
            action->setIcon(Icon::fromSvg("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'><path d='M2 2h12v12H2z'/></svg>"));
            toolbar->addAction(action);
        }
        toolbar->setWrapping(true);
        return toolbar;
    };
    auto first = makeToolbar(), second = makeToolbar();
    auto* a = first.get();
    auto* b = second.get();
    auto& firstTabs = dock->addPanel({.id = "first", .title = "First", .content = std::move(first)});
    auto& secondTabs = dock->addPanel({.id = "second", .title = "Second", .content = std::move(second)}, &firstTabs, DockSide::Bottom, 0.5f);
    dock->addPanel(panel("body"), &secondTabs, DockSide::Bottom, 0.8f);
    firstTabs.setMinimumSize({36, 36});
    secondTabs.setMinimumSize({36, 36});
    firstTabs.setTabBarHidden(true);
    secondTabs.setTabBarHidden(true);
    screen.open(std::move(dock), {}, {800, 600});
    const auto ah = a->size().height, bh = b->size().height;
    tests::testScheduler().setAnimationsEnabled(true);
    for (const bool hidden : {false, true, false, true}) {
        firstTabs.setTabBarHidden(hidden);
        secondTabs.setTabBarHidden(hidden);
        for (int step = 0; step < 20; ++step) {
            tests::advance(std::chrono::milliseconds(20));
            screen.layout();
            CHECK(std::abs(a->size().height - ah) < 1);
            CHECK(std::abs(b->size().height - bh) < 1);
        }
    }
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(toolbarStacksRejectPanelMergesAndDoNotShowFloatButtons) {
    Screen screen;
    Tools tools(screen, {0, 0});
    auto toolbar = std::make_unique<ToolBar>();
    toolbar->setWrapping(true);
    auto& tabs = tools.area->addPanel({.id = "toolbar", .title = "Toolbar", .content = std::move(toolbar)}, nullptr, DockSide::Top, 0.12f);
    screen.layout();
    CHECK(tabs.children()[1]->children().empty());
    auto& separate = tools.area->addPanel(panel("newPanel"), &tabs);
    screen.layout();
    CHECK(&separate != &tabs && tabs.count() == 1 && tabs.toolbarOnly());
    const auto center = tabs.mapToRoot(tabs.guide(DockSide::Center).center()) + tools.window->position;
    screen.drag(*tools.window, panelTab(screen, *tools.area, "palette"), center);
    CHECK(tools.area->tabsOf("palette") != tools.area->tabsOf("toolbar"));
    CHECK(tools.area->tabsOf("toolbar")->count() == 1);
}

TEST(topEdgeGuideRemainsActiveOverAToolbarsTabBar) {
    Screen screen;
    Tools tools(screen, {0, 0});
    auto toolbar = std::make_unique<ToolBar>();
    toolbar->setWrapping(true);
    auto& tabs = tools.area->addPanel({.id = "toolbar", .title = "Toolbar", .content = std::move(toolbar)}, nullptr, DockSide::Top, 0.12f);
    tabs.setTabBarHidden(false);
    screen.layout();
    const auto point = tools.area->mapToRoot({tools.area->size().width / 2, 24}) + tools.window->position;
    const auto inToolbar = tabs.mapFromRoot(point - tools.window->position);
    CHECK(inToolbar.y >= 0 && inToolbar.y < tabs.barHeight());
    screen.drag(*tools.window, panelTab(screen, *tools.area, "palette"), point);
    auto* placed = tools.area->tabsOf("palette");
    CHECK(placed && placed->area() == tools.area);
    CHECK(placed && placed->mapToRoot({}).y < tools.area->tabsOf("toolbar")->mapToRoot({}).y);
    CHECK(tools.area->tabsOf("toolbar")->count() == 1);
}

TEST(restoringAnOldMixedToolbarStackSeparatesItsPanels) {
    Screen screen;
    Tools tools(screen, {0, 0});
    auto toolbar = std::make_unique<ToolBar>();
    toolbar->setWrapping(true);
    tools.area->addPanel({.id = "toolbar", .title = "Toolbar", .content = std::move(toolbar)}, nullptr, DockSide::Top);
    CHECK(tools.area->restoreLayout(R"({"tabs":["graph","toolbar","palette"]})"));
    screen.layout();
    auto* bar = tools.area->tabsOf("toolbar");
    CHECK(bar && bar->toolbarOnly() && bar->count() == 1);
    CHECK(bar != tools.area->tabsOf("graph") && bar != tools.area->tabsOf("palette"));
    CHECK(tools.area->panelIds().size() == 3);
}

TEST(aTableCanDockInTheVacantRoomBelowItsToolbars) {
    for (const bool systemCarries : {false, true}) {
        Screen screen;
        screen.places = !systemCarries;
        screen.carries = systemCarries;
        auto dock = std::make_unique<DockArea>();
        auto* area = dock.get();
        auto& table = area->addPanel(panel("table"));
        for (const char* id : {"firstToolbar", "secondToolbar"}) {
            auto toolbar = std::make_unique<ToolBar>();
            toolbar->setWrapping(true);
            auto& tabs = area->addPanel({.id = id, .title = id, .content = std::move(toolbar)}, &table, DockSide::Top, 0.1f);
            tabs.setTabBarHidden(true);
        }
        auto& home = screen.open(std::move(dock), {}, {800, 600});
        area->toggleFloating("table");
        screen.layout();
        CHECK(area->size().height > 400);
        float bottom = area->mapToRoot({}).y;
        for (const char* id : {"firstToolbar", "secondToolbar"}) {
            auto* tabs = area->tabsOf(id);
            bottom = std::max(bottom, tabs->mapToRoot({}).y + tabs->size().height);
        }
        const Point target{area->mapToRoot({}).x + area->size().width / 2,
            (bottom + area->mapToRoot({}).y + area->size().height) / 2};
        auto& floating = *screen.all.front();
        if (systemCarries) {
            const auto tab = panelTab(screen, *area, "table");
            screen.press(floating, tab);
            screen.moveTo(floating, {tab.x + 10, tab.y});
            screen.moveTo(floating, {tab.x + 900, tab.y + 900});
            CHECK(screen.systemDrag.has_value());
            if (!screen.systemDrag) continue;
            auto drag = *std::exchange(screen.systemDrag, std::nullopt);
            drag.moved(home.root.get(), target);
            drag.ended(home.root.get(), target);
            screen.closeWindows();
            screen.layout();
        } else screen.drag(floating, panelTab(screen, *area, "table"), target);
        CHECK(area->tabsOf("table")->area() == area);
        CHECK(area->tabsOf("table")->count() == 1);
        tests::advance(std::chrono::seconds(2));
        screen.layout();
        const auto tiled = [&](auto& self, const Widget& widget) -> void {
            if (const auto* split = dynamic_cast<const Splitter*>(&widget)) {
                float occupied = split->style().thickness * static_cast<float>(split->children().size() - 1);
                for (const auto& child : split->children())
                    occupied += split->orientation() == Orientation::Vertical ? child->size().height : child->size().width;
                const auto span = split->orientation() == Orientation::Vertical ? split->size().height : split->size().width;
                CHECK(std::abs(occupied - span) < 1);
            }
            for (const auto& child : widget.children()) self(self, *child);
        };
        tiled(tiled, *area);

    }
}

TEST(resizingTheFirstToolbarTakesRoomFromTheTableBeyondTheSecondToolbar) {
    Screen screen;
    tests::testScheduler().setAnimationsEnabled(false);
    auto dock = std::make_unique<DockArea>();
    const auto toolbar = [] {
        auto bar = std::make_unique<ToolBar>();
        bar->setWrapping(true);
        return bar;
    };
    auto& first = dock->addPanel({.id = "first", .title = "First", .content = toolbar()});
    auto& second = dock->addPanel({.id = "second", .title = "Second", .content = toolbar()}, &first, DockSide::Bottom);
    auto& table = dock->addPanel(panel("table"), &second, DockSide::Bottom);
    first.setTabBarHidden(true);
    second.setTabBarHidden(true);
    auto& window = screen.open(std::move(dock), {}, {800, 600});
    auto* split = dynamic_cast<Splitter*>(first.parent());
    CHECK(split);
    if (!split) return;
    split->resizePane(first, 40);
    split->resizePane(second, 45);
    screen.layout();
    const auto firstHeight = first.size().height, secondHeight = second.size().height, tableHeight = table.size().height;
    const auto grip = split->mapToRoot(split->handles()[0].center());
    screen.press(window, grip);
    screen.moveTo(window, {grip.x, grip.y + 10});
    screen.release(window, {grip.x, grip.y + 10});
    screen.layout();
    CHECK(first.size().height > firstHeight + 5);
    CHECK(std::abs(second.size().height - secondHeight) < 1);
    CHECK(table.size().height < tableHeight - 5);
}

TEST(preferredToolbarKeepsItsThicknessWhenTheTableFloats) {
    Screen screen;
    tests::testScheduler().setAnimationsEnabled(false);
    auto dock = std::make_unique<DockArea>();
    auto* area = dock.get();
    auto bar = std::make_unique<ToolBar>();
    auto* toolbar = bar.get();
    area->addToolBar("toolbar", "Toolbar", std::move(bar));
    area->addPanel(panel("table"), area->tabsOf("toolbar"), DockSide::Bottom, 0.9f);
    screen.open(std::move(dock), {}, {800, 600});
    const float initial = toolbar->size().height;
    for (int cycle = 0; cycle < 3; ++cycle) {
        area->toggleFloating("table");
        screen.layout();
        CHECK(std::abs(toolbar->size().height - initial) < 1);
        area->tabsOf("table")->area()->toggleFloating("table");
        screen.closeWindows();
        screen.layout();
        CHECK(std::abs(toolbar->size().height - initial) < 1);
    }
}

TEST(sideDockingATableKeepsTheToolbarGroupPreferredHeight) {
    Screen screen;
    tests::testScheduler().setAnimationsEnabled(false);
    auto dock = std::make_unique<DockArea>();
    auto* area = dock.get();
    auto& table = dock->addPanel(panel("table"));
    auto first = std::make_unique<ToolBar>(), second = std::make_unique<ToolBar>();
    auto* a = first.get(); auto* b = second.get();
    area->addToolBar("first", "First", std::move(first), &table);
    area->addToolBar("second", "Second", std::move(second), &table);
    screen.open(std::move(dock), {}, {800, 600});
    const float ah = a->size().height, bh = b->size().height;
    area->toggleFloating("table");
    screen.layout();
    const auto origin = area->mapToRoot({});
    const Point edge{origin.x + 24, origin.y + area->size().height / 2};
    auto& floating = *screen.all.front();
    screen.drag(floating, panelTab(screen, *area, "table"), edge);
    CHECK(area->tabsOf("table")->area() == area);
    CHECK(std::abs(a->size().height - ah) < 1);
    CHECK(std::abs(b->size().height - bh) < 1);
}

TEST(floatingToolbarHasNoMaximizeButtonOrTitleDoubleClick) {
    Screen screen;
    auto dock = std::make_unique<DockArea>();
    auto* area = dock.get();
    area->addToolBar("toolbar", "Toolbar", std::make_unique<ToolBar>());
    area->addPanel(panel("body"), area->tabsOf("toolbar"), DockSide::Bottom);
    screen.open(std::move(dock), {}, {800, 600});
    area->toggleFloating("toolbar");
    screen.layout();
    auto* floated = area->tabsOf("toolbar")->area();
    CHECK(!floated->maximizable());
    auto& window = *screen.all.front();
    const auto title = area->tabsOf("toolbar")->mapToRoot({100, 10});
    const int before = window.host.toggled;
    window.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, true, 2, title});
    window.root->dispatch(platform::MouseButtonChanged{1, platform::MouseButton::Left, false, 2, title});
    CHECK(window.host.toggled == before);
    const auto inspect = [&](auto& self, const Widget& widget) -> void {
        if (auto* button = dynamic_cast<const WindowButton*>(&widget); button && widget.visibleInTree())
            CHECK(button->kind() != WindowButtonKind::Maximize);
        for (const auto& child : widget.children()) self(self, *child);
    };
    inspect(inspect, *floated);
}

TEST(aPanelToolbarCanOnlyDockInsideItsOwningPanel) {
    Screen screen;
    auto outer = std::make_unique<DockArea>();
    auto* workspace = outer.get();
    auto first = std::make_unique<DockArea>(), second = std::make_unique<DockArea>();
    auto* firstArea = first.get();
    auto* secondArea = second.get();
    first->setCenter(std::make_unique<Widget>());
    second->setCenter(std::make_unique<Widget>());
    first->addToolBar("firstTools", "First tools", std::make_unique<ToolBar>());
    second->addToolBar("secondTools", "Second tools", std::make_unique<ToolBar>());
    auto& firstPanel = outer->addPanel({.id = "firstPanel", .title = "First panel", .content = std::move(first)});
    outer->addPanel({.id = "secondPanel", .title = "Second panel", .content = std::move(second)}, &firstPanel, DockSide::End);
    auto& window = screen.open(std::move(outer), {}, {1000, 700});
    firstArea->tabsOf("firstTools")->setTabBarHidden(false);
    screen.layout();
    const auto other = secondArea->center()->mapToRoot({secondArea->center()->size().width / 2, secondArea->center()->size().height / 2});
    screen.drag(window, panelTab(screen, *firstArea, "firstTools"), other);
    CHECK(firstArea->tabsOf("firstTools"));
    CHECK(!workspace->tabsOf("firstTools") && !secondArea->tabsOf("firstTools"));
    auto* tools = firstArea->tabsOf("firstTools");
    CHECK(tools->area()->floating());
    auto& floating = *screen.all.front();
    const auto outside = secondArea->mapToRoot({secondArea->size().width - 24, secondArea->size().height / 2});
    screen.drag(floating, panelTab(screen, *firstArea, "firstTools"), outside);
    CHECK(firstArea->tabsOf("firstTools")->area()->floating());
    const auto ownGuide = firstArea->center()->mapToRoot(DockArea::guide(*firstArea->center(), DockSide::Top).center());
    screen.drag(*screen.all.front(), panelTab(screen, *firstArea, "firstTools"), ownGuide);
    CHECK(firstArea->tabsOf("firstTools")->area() == firstArea);
    workspace->toggleFloating("firstPanel");
    screen.layout();
    CHECK(firstArea->root() == workspace->tabsOf("firstPanel")->root());
    CHECK(firstArea->tabsOf("firstTools")->root() == firstArea->root());
    CHECK(!secondArea->tabsOf("firstTools"));
}

TEST(floatingToolbarControlsAdaptToTheWindowsAllocatedHeight) {
    Screen screen;
    tests::testScheduler().setAnimationsEnabled(false);
    auto dock = std::make_unique<DockArea>();
    auto* area = dock.get();
    auto bar = std::make_unique<ToolBar>();
    auto* toolbar = bar.get();
    auto action = std::make_shared<Action>(LocalizedText("Run"));
    action->setIcon(Icon::fromSvg("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 16'><path d='M2 2h12v12H2z'/></svg>"));
    auto* button = &bar->addAction(action);
    area->addToolBar("toolbar", "Toolbar", std::move(bar));
    area->addPanel(panel("body"), area->tabsOf("toolbar"), DockSide::Bottom);
    screen.open(std::move(dock), {}, {800, 600});
    area->toggleFloating("toolbar");
    screen.layout();
    auto& floating = *screen.all.front();
    floating.root->setSize({400, 100});
    screen.layout();
    CHECK(toolbar->size().height >= 50);
    CHECK(button->size().height >= 47);
    const float large = button->size().height;
    floating.root->setSize({400, 80});
    screen.layout();
    CHECK(button->size().height < large);
    CHECK(button->size().height >= 24);
}

TEST(toolbarClosingReportsItsPlacementBeforeTakingTheContent) {
    Screen screen;
    Tools t(screen, {0, 0});
    auto bar = std::make_unique<ToolBar>();
    bar->addAction(std::make_shared<Action>(LocalizedText("Run")));
    t.area->addToolBar("toolbar", LocalizedText("Toolbar"), std::move(bar), nullptr, DockSide::Top, 0.05f, true);
    screen.layout();
    int closing = 0, closed = 0;
    bool expectFloating = false;
    std::string layout;
    Point position;
    Size size;
    std::optional<DockPanel> hidden;
    t.area->setOnPanelClosing([&](const std::string& id) {
        CHECK(id == "toolbar");
        auto* tabs = t.area->tabsOf(id);
        CHECK(tabs && tabs->root() && tabs->panelContent(*tabs->indexOf(id))->root());
        CHECK(tabs->area()->floating() == expectFloating);
        layout = tabs->area()->saveLayout();
        position = screen.windowPosition(*tabs->root());
        size = tabs->root()->size();
        ++closing;
    });
    t.area->setOnPanelClosed([&](DockPanel panel) {
        CHECK(closing == closed + 1);
        CHECK(panel.closable && !t.area->tabsOf(panel.id));
        hidden = std::move(panel);
        ++closed;
    });
    t.area->closePanel("toolbar");
    CHECK(closing == 1 && closed == 1);
    auto& reopened = t.area->reopenPanel(std::move(*hidden));
    screen.layout();
    CHECK(reopened.toolbarOnly() && reopened.mapToRoot({}).y < t.graph->mapToRoot({}).y);
    t.area->toggleFloating("toolbar");
    screen.layout();
    expectFloating = true;
    const auto* floatingRoot = t.area->tabsOf("toolbar")->root();
    screen.moveWindow(*floatingRoot, {250, 180});
    screen.closeWindow(*floatingRoot);
    screen.closeWindows();
    CHECK(closing == 2 && closed == 2);
    CHECK(position.x == 250 && position.y == 180);
    t.area->addPanel(std::move(*hidden), nullptr, DockSide::Top);
    CHECK(t.area->restoreFloating(layout, position, size));
    screen.layout();
    auto* restored = t.area->tabsOf("toolbar");
    CHECK(restored && restored->area()->floating());
    CHECK(screen.windowPosition(*restored->root()) == position);
    CHECK(restored->root()->size() == size);
}

TEST(solidToolbarControlsTravelIndividuallyWhenFloatedAndDocked) {
    struct MarkerButton : ToolButton {
        explicit MarkerButton(Color color) : ToolButton(std::make_shared<Action>(LocalizedText("Tool")), true), color(color) {}
        Color color;
        void paint(PaintContext& context) override {
            ToolButton::paint(context);
            context.painter.drawBrick({.center = {size().width / 2, size().height / 2, 0}, .halfSize = {3, 3, 1}, .color = color, .shadow = 0});
        }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    Screen screen;
    screen.context.theme = Theme::dark(ThemeStyle::Solid);
    Tools t(screen, {0, 0});
    auto toolbar = std::make_unique<ToolBar>();
    constexpr Color colors[]{{1, 0, 1, 1}, {0, 1, 0, 1}, {0, 1, 1, 1}};
    for (const auto color : colors) toolbar->addWidget(std::make_unique<MarkerButton>(color));
    t.area->addToolBar("toolbar", LocalizedText("Toolbar"), std::move(toolbar));
    screen.layout();
    const auto markers = [&](UiRoot& root) {
        paint::DrawList list;
        root.paint(list);
        std::vector<paint::SceneVertex> result;
        for (const auto color : colors) {
            // The intro can still be fading; recognize the marker independently of its alpha.
            const auto found = std::find_if(list.sceneVertices.begin(), list.sceneVertices.end(), [&](const auto& v) {
                return (v.color & 0x00ffffffu) == (paint::packColor(color) & 0x00ffffffu) && (v.color >> 24) > 0;
            });
            CHECK(found != list.sceneVertices.end());
            if (found != list.sceneVertices.end()) result.push_back(*found);
        }
        return result;
    };
    const auto independent = [&](const auto& vertices) {
        CHECK(vertices.size() == 3);
        if (vertices.size() < 3) return;
        bool differs = false;
        for (std::size_t i = 1; i < vertices.size(); ++i) {
            for (int j = 0; j < 4; ++j)
                differs |= std::abs(vertices[i].rotation[j] - vertices[0].rotation[j]) > 0.0001f;
            differs |= std::abs(vertices[i].center[2] - vertices[0].center[2]) > 0.01f;
        }
        CHECK(differs);
    };
    for (int repeat = 0; repeat < 12; ++repeat) {
        t.area->toggleFloating("toolbar");
        screen.layout();
        tests::advance(screen.context.theme.dock.rising / 3);
        auto* root = t.area->tabsOf("toolbar")->root();
        independent(markers(*root));
        tests::advance(std::chrono::seconds(1));
        t.area->tabsOf("toolbar")->area()->toggleFloating("toolbar");
        screen.closeWindows();
        screen.layout();
        tests::advance(screen.context.theme.dock.landing * 2 / 3);
        independent(markers(*t.window->root));
        tests::advance(std::chrono::seconds(1));
        const auto settled = markers(*t.window->root);
        for (const auto& vertex : settled) {
            CHECK(std::abs(vertex.rotation[0]) < 0.0001f && std::abs(vertex.rotation[1]) < 0.0001f && std::abs(vertex.rotation[2]) < 0.0001f);
            CHECK(std::abs(vertex.center[2]) < 0.01f);
        }
    }
    std::optional<DockPanel> hidden;
    t.area->setOnPanelClosed([&](DockPanel panel) { hidden = std::move(panel); });
    t.area->closePanel("toolbar");
    t.area->reopenPanel(std::move(*hidden));
    screen.layout();
    tests::advance(screen.context.theme.dock.rising / 3);
    independent(markers(*t.window->root));
    tests::advance(std::chrono::seconds(1));
    t.area->toggleFloating("toolbar");
    tests::advance(std::chrono::seconds(1));
    const auto saved = t.area->tabsOf("toolbar")->area()->saveLayout();
    t.area->closePanel("toolbar");
    screen.closeWindows();
    t.area->reopenPanel(std::move(*hidden));
    CHECK(t.area->restoreFloating(saved, {200, 200}, {600, 100}, true));
    screen.layout();
    tests::advance(screen.context.theme.dock.rising / 3);
    independent(markers(*t.area->tabsOf("toolbar")->root()));
    tests::testScheduler().setAnimationsEnabled(false);
}

TEST(aTravellingChartKeepsItsOwnPieceMotionAndStableLayout) {
    struct Probe : Gauge {
        using Chart::entranceProgress;
        using Chart::entranceWay;
        void paint(PaintContext& context) override {
            Gauge::paint(context);
            // A chart-frame marker has no piece animation of its own.
            context.painter.drawBrick({.center = {40, 50, 0}, .halfSize = {3, 4, 1}, .color = {1, 0, 1, 1}, .shadow = 0});
        }
    };
    tests::testScheduler().setAnimationsEnabled(true);
    for (bool nested : {false, true}) {
        Screen screen;
        screen.context.theme = Theme::dark(ThemeStyle::Solid);
        Tools t(screen, {});
        auto made = std::make_unique<Probe>();
        auto& chart = *made;
        auto style = screen.context.theme.chart;
        style.entrance = std::chrono::milliseconds(1200);
        chart.setStyle(style);
        using M = Chart::EntranceMotion;
        const M requested = nested ? M::Spiral : M::Rain;
        chart.setEntranceMotion(requested);
        std::unique_ptr<Widget> content;
        if (nested) {
            content = std::make_unique<Widget>();
            content->add(std::move(made));
        } else content = std::move(made);
        t.area->addPanel({"chart", "Chart", std::move(content)}, t.graph);
        screen.layout();
        tests::advance(std::chrono::seconds(2));
        const auto checkFrame = [&](bool floating) {
            paint::DrawList list;
            chart.root()->paint(list);
            const auto way = static_cast<M>(chart.entranceWay());
            if (floating && requested == M::Rain) {
                CHECK(way == M::Rise || way == M::Flip || way == M::Wave ||
                      way == M::Spiral || way == M::Bank || way == M::Swing);
            } else {
                CHECK(way == requested);
            }
            CHECK(std::abs(chart.entranceProgress() - 2.0f / 3.0f) < 0.01f);
            const auto marker = std::find_if(list.sceneVertices.begin(), list.sceneVertices.end(), [](const auto& v) {
                return v.color == paint::packColor({1, 0, 1, 1});
            });
            CHECK(marker != list.sceneVertices.end());
            if (marker == list.sceneVertices.end()) return;
            const auto expected = chart.mapToRoot({40, 50});
            CHECK(std::abs(marker->center[0] - expected.x) < 0.01f && std::abs(marker->center[1] - expected.y) < 0.01f);
            CHECK(std::abs(marker->center[2]) < 0.01f);
            CHECK(std::abs(marker->rotation[0]) < 0.0001f && std::abs(marker->rotation[1]) < 0.0001f && std::abs(marker->rotation[2]) < 0.0001f);
            CHECK(std::abs(marker->halfSize[0] - 3) < 0.01f && std::abs(marker->halfSize[1] - 4) < 0.01f);
        };
        const auto duration = chart.entranceDuration();
        t.area->toggleFloating("chart");
        screen.layout();
        tests::advance(duration * 2 / 3);
        checkFrame(true);
        tests::advance(duration / 3);
        t.area->tabsOf("chart")->area()->toggleFloating("chart");
        screen.closeWindows();
        screen.layout();
        const auto finalSize = chart.size();
        const Duration landing = screen.context.theme.dock.landing;
        const auto delay = landing * 2 / 3 * 55 / 100;
        const auto contentDuration = std::max(landing - delay, duration * 3 / 4);
        tests::advance(delay / 2);
        screen.layout();
        CHECK(chart.size() == finalSize);
        CHECK(chart.entranceProgress() == 0);
        tests::advance(delay - delay / 2 + contentDuration * 2 / 3);
        checkFrame(false);
    }
    tests::testScheduler().setAnimationsEnabled(false);
}
