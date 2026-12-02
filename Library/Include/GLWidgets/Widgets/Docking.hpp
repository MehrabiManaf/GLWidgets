// SPDX-FileCopyrightText: 2026 Abdolmanaf Mehrabi Sisakht
// SPDX-License-Identifier: MIT
#pragma once
// Docked panels: the tools of a document (a node palette, an inspector, an output log), each in a tab of a stack, the
// stacks split side by side or one above the other. The user rearranges them with the mouse: while a tab is dragged, the
// stack under the mouse shows its guides, a cross of five in its middle. Let go on the middle one or on the stack's tabs,
// the tab joins them; on one of the four around it, it makes a new stack on that side. Where it would go shows. A stack
// left without tabs goes, and a split left with one pane gives way to it. Each split's handle shares the room between its
// panes.
//
// The widgets are the layout: a DockArea holds one node, a DockTabs (a stack) or a DockSplit (a Splitter of nodes). The
// tree is saved and restored as JSON (saveLayout / restoreLayout), panels known by their ids.
//
// Across windows (with a DockingHost: Application), as in Visual Studio and Unreal Engine: a tab dragged out of its stack's
// tab bar floats at once. Its panel goes into a window of its own, a tool window above the area's with a DockArea of the
// same group, and that window follows the mouse; let go on a guide, it docks there, elsewhere it stays where it is. A
// floating window has no title bar of its own: the tab bars along its top are, with the window buttons at their end.
// Dragged by them, the window moves the same way and docks all its panels where it is let go on a guide; dragged by its
// only tab, too. A stack's tab bar where it has no tab is the title of its group of panels: dragged, the whole group floats
// and docks as one tab does (keeping the tab it shows). Panels move between the areas of a group as within one; a floating window goes when its last panel
// leaves; closed by the user, its panels are closed as by their tabs (onPanelClosed), those that cannot be closed going
// back to the area they came from. The floating windows show while their area
// does (they hide with its major tab), and close with it.
//
// Where the system places windows itself (Wayland: DockingHost::placesWindows), a tab is dragged in its window only, with
// the same guides; let go out of its window, its panel floats in a window the system places. A floating window moves by
// its title as any window does, and its float button docks it back.
//
// Every panel says who owns it (DockPanel::scope), and goes only into areas of that scope:
// - MajorTab: a panel of one major tab (a script's palette, its inspector), in the area that major tab shows. It hides with
//   its major tab.
// - Global: a panel of the application (an output log, the files). Each window has an area of its own around its major
//   tabs (setCenter): global panels dock there, in any window, and stay whichever major tab is shown. When a window closes,
//   its global panels go to another one.
//
// A stack of one panel may hide its tab bar (its button, or setTabBarHidden): the panel takes all of the stack, and a little
// triangle in its start corner shows the bar again. Where the user knows the panels, it gives them their room.
//
// A stack's tabs are each as wide as their title (cut with … past the style's maximum); when they do not fit they scroll,
// by the wheel and by a thin bar along the bottom of the tab bar, the tab shown kept in view. At the end of the tab bar are
// the buttons of the panel shown (DockPanel::buttons) and the stack's float button: it floats the panel shown, or, in a
// floating window, docks it back in its area.
//
// Start and End are the sides of the layout direction (Start is the right in right to left).
#include <GLWidgets/Export.hpp>
#include <GLWidgets/Widgets/Animation.hpp>
#include <GLWidgets/Widgets/Localization.hpp>
#include <GLWidgets/Widgets/Menu.hpp>
#include <GLWidgets/Widgets/Splitter.hpp>
#include <GLWidgets/Widgets/Theme.hpp>
#include <GLWidgets/Widgets/Widget.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace glw {

class DockArea;
class DockingHost;
class ToolBar;
struct DockGroup;

// Who a panel belongs to, and so which areas take it (see above).
enum class DockScope : std::uint8_t { MajorTab, Global };

enum class DockSide : std::uint8_t {
    Center,                 // in the stack, as a tab
    Start,                  // a new stack beside it, on the start side
    End,
    Top,
    Bottom,
};

// A button at the end of a stack's tab bar, for the panel shown.
struct DockButton {
    std::function<void(PaintContext&, const Rect&, Color)> icon;   // draws it in the rectangle, in the color
    std::function<void()> onClick;          // after the event
};

// A panel to dock: a tool shown in a tab.
struct DockPanel {
    std::string id;                         // unique in its dock area: what saved layouts know it by
    LocalizedText title;
    std::unique_ptr<Widget> content;
    bool closable = true;                   // a × on its tab
    std::vector<DockButton> buttons{};      // on the tab bar while it is shown, before the float button
    DockScope scope = DockScope::MajorTab;  // the areas it goes into: of its scope only
    bool animatePageChange = true;          // allow the stack to blend this page with another during a layout change
};

// A stack of panels: their tabs, and the content of the one shown under them.
class GLW_EXPORT DockTabs : public Widget {
public:
    DockTabs();
    std::optional<Arrival> tabArrival(std::size_t index) const;

    std::size_t count() const { return entries_.size(); }
    const std::string& panelId(std::size_t index) const { return entries_[index].id; }
    const LocalizedText& panelTitle(std::size_t index) const { return entries_[index].title; }
    Widget* panelContent(std::size_t index) const { return entries_[index].content; }
    // Its own minimum, and room for the least of each of its panels (shown or not: a tab chosen fits) under its tab bar.
    Size leastSize() const override;
    Size greatestSize(Size available = {unbounded, unbounded}) const override;
    Size sizeHint() const override;
    SizePolicy horizontalSizePolicy() const override;
    SizePolicy verticalSizePolicy() const override;
    bool toolbarOnly() const;
    bool compactToolbarHeader() const;
    std::optional<std::size_t> indexOf(std::string_view id) const;
    // The panel at `index` known by another id, its tab showing another title (where it is: what it shows stays).
    void renamePanel(std::size_t index, std::string id, LocalizedText title);
    std::size_t active() const { return active_; }
    void setActive(std::size_t index);
    // Briefly drop the stack body and its selected tab when a new document opens.
    void playPageDrop();
    float pageDropOffset() const { return pageDrop_.value(); }
    DockArea* area() const;
    const DockStyle& style() const;

    // Adds `panel` (at `index`, at the end by default) and shows it.
    void add(DockPanel panel, std::size_t index = std::numeric_limits<std::size_t>::max());

    // Where its guide for `side` is (its coordinates), shown while a tab is dragged over it: the middle of the cross for
    // Center, the one on that side of it for the others (Start and End mirrored with the direction).
    Rect guide(DockSide side) const;

    // With one panel only: its tab bar hidden (by its tab's menu, the right button), the panel taking all of the stack; the
    // tongue hanging from its top edge, at its start, shows the bar again (pressed): drawn as the style's tabs are, it
    // comes as the bar goes and goes as it comes, and grows under the mouse, a chevron in it. Shown again by itself when another panel joins it. Not
    // in a floating window, whose tab bar is its title. The bar slides away and back (the theme's normal motion).
    void setTabBarHidden(bool hidden);
    bool tabBarHidden() const { return barHidden_; }
    float barHeight() const;                // its tab bar's: none while it is hidden, less while it slides
    // Where the tongue that shows the bar again is (its coordinates; what the mouse presses: a little more), while the
    // bar is hidden.
    Rect revealCorner() const;
    // Takes the panel at `index` out: the caller has it now.
    DockPanel take(std::size_t index);
    // Its panel at `from` put at `to` among its tabs (shown).
    void moveTab(std::size_t from, std::size_t to);

protected:
    Size measureContent(Size available) override;
    void arrangeContent(const Rect& content) override;
    void paint(PaintContext& context) override;
    void paintOver(PaintContext& context) override;
    void onPreviewMouse(MouseEvent& event) override;
    void onHoverChanged(bool hovered) override;
    void onRootChanged() override;
    void onVisibleChanged(bool visible) override;
    std::optional<Arrival> arrival() const override;
    std::optional<Arrival> childArrival(const Widget& child) const override;
    bool paintsHiddenChild(const Widget& child) const override;
    std::optional<paint::Lifted> childLifted(const Widget& child) const override;

private:
    friend class DockArea;
    // Panels docked into it from a floating window: what it paints falls into its place, over the style's landing
    // (DockStyle::landing; none when it is zero). Floated into a window of its own: it rises into it from behind
    // (DockStyle::rising).
    // `from`: where it was (its root's dips), to come from there.
    struct PreviousLayout {
        std::optional<Rect> tab;
        std::optional<Rect> window;
        ArrivalBounds controls;
        std::optional<Point> localDrop;
    };
    void land(std::optional<Rect> from, bool wholeStack, PreviousLayout previous);
    void rise();
    std::optional<Arrival> arrivalFor(const Widget& target) const;
    void arrive(const Widget& target, bool fromBehind, std::optional<Rect> from = std::nullopt);
    void finishArrival();
    struct Entry {
        std::string id;
        LocalizedText title;
        Widget* content = nullptr;          // a child, shown when it is the active one
        bool closable = true;
        std::vector<DockButton> buttons;
        DockScope scope = DockScope::MajorTab;
        bool animatePageChange = true;
    };
    void rebuildBar();
    void rebuildTools();                    // the buttons of the panel shown, the float button
    // In a floating window: its bar is the window's title where it has no tab (`title`), and leaves `reserve` at its
    // `left` or right for the window buttons.
    void setTitleArea(bool title, float reserve, bool left);
    void barStepped();                      // the bar slid
    bool barGone() const;                   // hidden, all the way

    std::vector<Entry> entries_;
    std::size_t active_ = 0;
    Widget* bar_ = nullptr;                 // the tabs, scrolled when they do not fit
    Widget* tools_ = nullptr;               // the buttons after them
    float reserve_ = 0;
    bool reserveLeft_ = false;
    bool title_ = false;
    bool barHidden_ = false;
    std::optional<Rect> paintedTab_;
    Rect selectionFrom_;
    Animation selectionMove_{[this] { invalidatePaint(); }};
    std::optional<float> toolbarHeight_;
    Animation barShown_{[this] { barStepped(); }};      // how much of the bar shows, from 0 to 1
    bool cornerHovered_ = false;
    Animation cornerGrown_{[this] { invalidatePaint(); }};      // the tongue under the mouse: from 0 to 1
    std::optional<Rect> previousCell_;
    const Widget* previousPage_ = nullptr;
    bool blendPages_ = true;
    void placePageDrop();
    void finishPageDrop();
    Animation pageDrop_{[this] { placePageDrop(); }};
    bool resizing_ = false;
    PreviousLayout previous_;
    Animation landing_{[this] {
        if (!landing_.running()) finishArrival();
        invalidatePaint();
    }};
    const Widget* arrivalTarget_ = nullptr;
    Arrival motion_;
    struct LandingTimeline {
        struct Layer {
            float begin = 0;
            float end = 1;
            float at(float progress) const;
        };
        Layer stack, tab, content, opacity;
        Duration total{};
        Duration contentDelay{};
        static LandingTimeline compose(Duration duration, Duration chart);
    };
    LandingTimeline timeline_;
};

// Nodes side by side (horizontal) or one above the other, with handles between them.
class GLW_EXPORT DockSplit : public Splitter {
public:
    explicit DockSplit(Orientation orientation) : Splitter(Props{orientation, std::nullopt}) {}

protected:
    Rect paneCell(Widget& pane, Rect cell) const override;
    // the theme's dock splitter: a gap between islands
    void onRootChanged() override;
    void onStyleChanged() override;
};

class GLW_EXPORT DockArea : public Widget {
public:
    explicit DockArea(DockScope scope = DockScope::MajorTab);
    bool maximizable() const override;
    ~DockArea() override;

    // The panels it takes: of this scope only.
    DockScope scope() const { return scope_; }
    // What its panels dock around, if it has one (set before it has panels): a script's view in the area of its major tab,
    // a window's major tabs in its Global area. It is not a panel: never moved, floated nor closed; its room is kept (it
    // keeps at least 160 x 100 dips, more if its own minimum says), with no panel it fills the area, and a tab dragged over
    // it docks on one of its sides only.
    void setCenter(std::unique_ptr<Widget> center);
    Widget* center() const { return center_; }
    // Its center a stack of panels: the documents of an editor (a script's graphs), in tabs as any stack's - closed, moved,
    // floated, docked into it and out of it - that stays when its last panel goes, its room kept, empty. Panels docked
    // around it go beside it; addPanel(panel, center, DockSide::Center) puts one in it. Saved layouts keep what it has.
    DockTabs& setCenterStack();
    // Its center stack's documents kept in it (an editor's, whose documents are not tools): their tabs only move along its
    // bar - not floated, not docked elsewhere - and the other panels do not go into it, only beside it. Off by default.
    void setCenterFixed(bool fixed);
    bool centerFixed() const { return centerFixed_; }
    // Its center, when it is a stack (setCenterStack).
    DockTabs* centerStack() const;
    // An area of the same group around `center`, for another window: panels move between them as between an area and its
    // floating windows (a window opened by a major tab torn off gets one, around its major tabs).
    std::unique_ptr<DockArea> makeSibling(std::unique_ptr<Widget> center);

    // Adds `panel` (of its scope). The first one fills the area (beside its center, on the End side, taking `share`, when
    // it has one). Then: in the stack of `nextTo` (Center), or in a new stack beside it taking `share` of its room; with no
    // `nextTo`, in the first stack (Center) or beside everything there is. `nextTo` is a stack of the area, or its center
    // (beside it: on the End side for Center).
    DockTabs& addPanel(DockPanel panel, Widget* nextTo = nullptr, DockSide side = DockSide::Center, float share = 0.5f);
    // Adds a compact, isolated toolbar panel. Content limits, hidden tabs and
    // docking targets are managed by the framework.
    DockTabs& addToolBar(std::string id, LocalizedText title, std::unique_ptr<ToolBar> toolbar,
        Widget* nextTo = nullptr, DockSide side = DockSide::Top, float share = 0.05f, bool closable = false);
    // Reopens a closed panel beside its previous neighbours, falling back to addPanel when they are gone.
    DockTabs& reopenPanel(DockPanel panel);
    bool hasRememberedPlacement(std::string_view id) const;
    // Takes the panel `id` out: its content goes back to the caller (none when there is no such panel).
    std::unique_ptr<Widget> removePanel(std::string_view id);
    // The panel `id` known by `newId` from now on (saved layouts too), its tab showing `title`, where it is. False when
    // there is no such panel, or another has that id.
    bool renamePanel(std::string_view id, std::string newId, LocalizedText title);
    // These, and removePanel, know the panels of the floating windows of the area too.
    DockTabs* tabsOf(std::string_view id) const;
    std::vector<std::string> panelIds() const;
    // An area of a floating window (of another area: home()).
    bool floating() const { return floating_; }
    DockArea* home() const;
    // The areas of its floating windows (of its home's, for one of them).
    std::vector<DockArea*> floatingAreas() const;
    // Before a panel is taken out by Close (including a floating window's Close): its layout and window are still available.
    // An observer only: it must not change the dock tree.
    void setOnPanelClosing(std::function<void(const std::string&)> handler) { onPanelClosing_ = std::move(handler); }
    // A panel's × was pressed: `handler` gets it (out of the area); without one it is destroyed.
    void setOnPanelClosed(std::function<void(DockPanel)> handler) { onPanelClosed_ = std::move(handler); }
    // A stack of the area (or of its floating windows) shows another panel: its id (the document the user went to).
    void setOnPanelShown(std::function<void(DockTabs&, const std::string&)> handler) { onPanelShown_ = std::move(handler); }
    // The choices are shared by the dock area and its floating windows. Empty follows the theme's random or default policy.
    void setLandingMotion(std::optional<LandingMotion> motion);
    void setRisingMotion(std::optional<RisingMotion> motion);
    // A tab's menu (the right button on it) is about to show, for the panel of `id` (of the area or of its floating
    // windows): `handler` may change its items - their icons, items of its own - before it does.
    void setOnTabMenu(std::function<void(const std::string& id, std::vector<MenuItem>& items)> handler) {
        onTabMenu_ = std::move(handler);
    }
    const std::function<void(const std::string&, std::vector<MenuItem>&)>& onTabMenu() const { return onTabMenu_; }

    // The arrangement as JSON, including where closed panels reopen. Floating windows have their own layouts.
    std::string saveLayout() const;
    // Arranges the panels it has as `layout` (from saveLayout) says. Panels it does not name go in the first stack; names
    // of panels it does not have are passed over. False, and `error`, when `layout` is not a layout (nothing changes).
    bool restoreLayout(std::string_view layout, std::string* error = nullptr);
    // The panels a saved layout names (none when it is not a layout).
    static std::vector<std::string> panelsIn(std::string_view layout);
    // A floating window at `position` (the screen) of `size` (dips), with the panels of the group `layout` names, arranged
    // as it says (a floating area's saveLayout): a saved workspace's (Workspace.hpp). False when it names none of them, or
    // there are no windows (no DockingHost). `animated`: play the style's entrance, for a panel reopened by the user.
    bool restoreFloating(std::string_view layout, Point position, Size size, bool animated = false);

    // ---- dragging a tab (DockTabs' tabs do it) ----

    // Where the guide for `side` is on `node` (a stack, or an area's center), in its coordinates.
    static Rect guide(const Widget& node, DockSide side);

    // The area has the mouse from now until it is let go (the tab may go before).
    void beginDrag(DockTabs& source, std::size_t index);
    void beginDrag(DockTabs& source, std::size_t index, Point press);
    // The mouse at `point` (the root's coordinates): out of its stack's tab bar, the panel floats; a window dragged follows
    // the mouse; where it would go is shown (by the area it would go to).
    void dragTo(Point point, bool allowSystemDrag = true);
    // Let go at `point`: the panel (the panels of the window dragged) moves there (after the event) when `drop` and it can.
    void endDrag(Point point, bool drop);
    bool dragging() const { return drag_.has_value(); }
    // A tab's × pressed: the panel goes (after the event).
    void closePanel(std::string_view id);
    // The float button: the panel `id` floats in a window by its stack's place; in a floating window, it goes back to the
    // area the window belongs to (after the event).
    void toggleFloating(std::string_view id);

protected:
    void arrangeContent(const Rect& content) override;
    void paintOver(PaintContext& context) override;
    void onMouse(MouseEvent& event) override;
    void onRootChanged() override;
    void onStyleChanged() override;
    void onVisibleChanged(bool visible) override;
    void onWindowClosing() override;

private:
    struct Drag {
        DockTabs* source = nullptr;         // the stack of the (first) panel dragged
        std::vector<std::string> ids;       // a tab's panel, a stack's (by its title), or a floating window's (by its title)
        std::string shown;                  // of them, the one shown: shown still where they go
        Widget* target = nullptr;           // a stack, or a center (on one of its sides)
        DockSide side = DockSide::Center;
        float share = 0.5f;                 // of the target's room, beside it
        float extent = 0;                   // a smaller pane keeps this length after the split is laid out
        DockArea* shownArea = nullptr;      // the one showing guides (and where it would go)
        const UiRoot* window = nullptr;     // the window following the mouse: a floating one, or the one torn off
        Point titleGrab{};                  // the press in the tab or the stack title
        bool tabGrab = false;
        Point grab{};                       // the mouse on the screen less that window's position
        bool tearing = false;               // the panel goes into a window of its own, after the event
        bool outOfWindow = false;           // the mouse is out of the window (where windows are not placed)
        bool system = false;                // carried by the system out of it (Wayland): its moves come from the host
    };

    Widget* node() const;                   // its first child: the root of the tree
    // Its tree's least (each stack's, each split's), with its padding.
    Size leastSize() const override;
    Size greatestSize(Size available = {unbounded, unbounded}) const override;
    DockTabs* firstTabs() const;
    DockingHost* host() const;
    // A host that places windows: windows follow the mouse, and a tab is looked for in all of them.
    bool placesWindows() const;
    std::size_t panelCount() const;         // its own (not its group's)
    // What of the group is under `point` of `root`: a stack, or an area's center; and that area.
    std::pair<Widget*, DockArea*> nodeAt(const UiRoot& root, Point point) const;
    bool inGroup(const DockArea* area) const;
    // Where the group's floating windows go above, and its panels go back to: an area with a window that stays open.
    DockArea* homeFor() const;
    // Where the panel of `source` would float, let go at `point` (the root's): its window's position and size.
    Size floatingSize(const DockTabs& source) const;
    std::pair<Point, Size> floatPlace(const Drag& drag, Point point) const;
    // Neither guides nor where a tab would go, shown.
    void clearDrop();
    // A new stack with `panel`, beside `target` (a node), on `side`, taking `share` of its room.
    static DockTabs& insertBeside(DockPanel panel, Widget& target, DockSide side, float share);
    // `tabs` without panels goes; a split left with one pane gives way to it.
    static void prune(DockTabs& tabs);
    // (Its window raised when it is another: not while a drag goes on, which would lose the mouse.)
    void move(const std::string& id, Widget& target, DockSide side, bool raise = true, float share = 0.5f);
    // All of them: the first as `move`, the others in its stack.
    void move(const std::vector<std::string>& ids, const std::string& shown, Widget& target, DockSide side, float share = 0.5f);
    // The panel `id` into a floating window at `position` (the screen) of `size` (dips); its area.
    DockArea* floatPanel(const std::string& id, Point position, Size size, bool focus = true);
    // All of them, in one stack of one floating window, `shown` shown; its area.
    DockArea* floatPanels(const std::vector<std::string>& ids, const std::string& shown, Point position, Size size, bool focus);
    // A drag of `ids`, from `source`, starting: the area has the mouse until it is let go.
    void startDrag(DockTabs& source, std::vector<std::string> ids, std::string shown, Point titleGrab, bool tabGrab = false);
    // The panel dragged into a window of its own, which the drag goes on with (after the event).
    void tearOff(Point point);
    // Where it would go over `over` at `at` (the root's coordinates there), shown by the area there; `shown`, the one that
    // showed it so far.
    void showDrop(const UiRoot* over, Point at, DockArea* shown);
    Rect sideDrop(Widget& target, DockSide side, Rect room);
    // The system's drag (out of its window, where the system carries drags between windows): over a window of the
    // application (none: off them), let go (over one of them; none: elsewhere).
    bool startSystemDrag();
    void systemDragMoved(const UiRoot* over, Point at);
    void systemDragEnded(const UiRoot* over, Point at);
    // The stack of this area whose title (its tab bar where it has no tab) is at `point` (its coordinates), if one is.
    DockTabs* titleAt(Point point) const;
    // A floating area: whether `point` is on its title, a top tab bar where it has no tab.
    bool onTitle(Point point) const;
    // A floating area dragged by its title: all its panels, its window following the mouse.
    void beginTitleDrag();
    // A floating area without panels: its window closes.
    void closeIfEmpty();
    // Its floating windows above its window, shown when it is.
    void showFloating(bool visible);
    // A floating area: its window buttons, in the order of the system.
    void makeButtons();

    std::shared_ptr<DockGroup> group_;
    DockScope scope_;
    Widget* center_ = nullptr;
    bool centerFixed_ = false;
    // A stack whose panels stay in it: a center stack that is fixed (setCenterFixed).
    bool fixedStack(const DockTabs* tabs) const;
    bool floating_ = false;
    std::optional<Drag> drag_;
    std::optional<Point> titlePress_;       // the root's: a title pressed, not dragged yet
    DockTabs* pressedStack_ = nullptr;      // its stack, when it is a stack's (none: a floating window's)
    std::optional<Rect> indicator_;         // where a tab dragged (from this area or another) would go
    // ... as it shows: moving from one place to the next, fading in and out
    Rect indicatorFrom_;
    Rect indicatorTo_;
    Animation indicatorMove_{[this] { invalidatePaint(); }};
    Animation indicatorShown_{[this] { invalidatePaint(); }};
    std::optional<Rect> vacantRoom() const;
    struct Guides {
        std::optional<Rect> vacant;
        Widget* node = nullptr;             // the stack (or the center) under the mouse (none: only the edges' guides)
        std::optional<DockSide> hovered;
        bool center = true;                 // a stack the tab is not dragged from: the middle guide too
        std::optional<DockSide> edge;       // the guide at that edge of all of the area under the mouse
    };
    std::optional<Guides> guides_;
    Widget* buttons_ = nullptr;             // a floating area's window buttons, over its node
    std::function<void(const std::string&)> onPanelClosing_;
    std::function<void(DockPanel)> onPanelClosed_;
    std::function<void(const std::string&, std::vector<MenuItem>&)> onTabMenu_;
    std::function<void(DockTabs&, const std::string&)> onPanelShown_;
    friend class DockTabs;
    friend class DockSplit;
    void beginReflow(std::chrono::milliseconds duration);
    void reflowStepped();
    Rect paneCell(Widget& pane, Rect cell);
    std::optional<Rect> previousCenterCell_;
    bool centerResizing_ = false;
    Animation reflow_{[this] { reflowStepped(); }};
    // A stack of the group, but its center stack: where a panel goes by default.
    DockTabs* firstSideTabs() const;
    // Where panel `id` of `source` (a stack of this area) is, kept as it floats: docked back (its window's dock button), it
    // goes there again (placeBack): its stack, if another panel is still in it; beside what was beside its stack
    // otherwise. As addPanel puts it where there is no such place.
    void rememberPlace(const DockTabs& source, const std::string& id);
    DockTabs& placeBack(DockPanel panel);
    // A tab dragged along its stack's tab bar (`point`, the root's dips): put where it is among the others. False when
    // the mouse is out of the bar.
    bool reorderTo(Point point);
    void movePanels(const std::vector<std::string>& ids, const std::string& shown, Widget& target, DockSide side, float share,
                    std::optional<Point> localDrop, float extent = 0);
    DockTabs::PreviousLayout previousLayout(const DockTabs& stack, std::size_t index, const UiRoot* destination) const;
    std::optional<Rect> landingRect(const Widget& widget, const UiRoot* destination) const;
    std::optional<Rect> landingRect(Rect local, const UiRoot* source, const UiRoot* destination) const;
};

} // namespace glw
