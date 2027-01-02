#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/TreeView.h>

// 트리 키·행 단추 시험이다(Docs/Design/UiToolkit 26.10절 — UE STreeView::OnKeyDown·STableRow):
// 오른쪽(펼치기 → 첫 자식, 자식 없음은 그대로), 왼쪽(접기 → 부모), Shift와 함께 하위까지
// 펼치기·접기, Alt는 처리하지 않음, 행 안 단추 누름은 선택을 바꾸지 않고 나머지 자리는 고른다.
// 펼침 알림(바뀐 키마다)과 모두 펼치기 합집합.

namespace rocks::ui {

namespace {

constexpr float TreeTestRowHeight = 10.0f;
constexpr Vec2 TreeTestExpanderSize{10, 10};

// 왼쪽에 펼침 화살표 같은 단추를 둔 행이다(행 자체는 누름을 처리하지 않는다).
class TreeTestRow final : public Element {
    ROCKS_UI_ELEMENT(TreeTestRow, Element)

public:
    explicit TreeTestRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    Result<void> Initialize(Allocator& allocator) noexcept {
        auto made = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        expander = made.Value();
        expander->SetDesiredSize(TreeTestExpanderSize);
        return TryAddChild(expander);
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    Result<void> Arrange(const Geometry& geometry) noexcept override {
        SetGeometry(geometry);
        return expander->ArrangeIfNeeded(
            geometry.MakeChild(TreeTestExpanderSize, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    SharedPtr<Button> expander;
};

// 1 ─ 10 ─ 100, 1 ─ 11, 2(자식 없음).
class TreeKeySource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return 2;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 ChildCount(uint64 key) const noexcept override {
        return key == 1 ? 2u : key == 10 ? 1u : 0u;
    }

    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
        return parent == 1 ? 10u + index : 100u;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<TreeTestRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        auto ready = row.Value()->Initialize(allocator);
        return ready ? Result<SharedPtr<Element>>::Success(row.Value())
                     : Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace

TEST(UiFramework_TreeViewArrowKeysExpandCollapseAndMoveAndRowButtonsKeepSelection) {
    SystemAllocator allocator;
    TreeKeySource source;
    Application app(allocator);
    auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TreeView& tree = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(tree.SetRowHeight(TreeTestRowHeight));
    const auto area = Geometry::Root({100, 60}, {});
    const auto layout = [&]() noexcept { return static_cast<bool>(app.UpdatePaintCache(area, 1)); };
    const auto press = [&](input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
        return layout();
    };
    const auto selected = [&]() noexcept { return tree.SelectedKey().ValueOr(0); };
    REQUIRE(layout());
    REQUIRE(tree.SelectIndex(0));
    REQUIRE(app.SetFocus(0, made.Value()));

    // 오른쪽: 접힌 1을 펼치고, 다시 누르면 첫 자식 10으로 간다.
    REQUIRE(press(input::Key::Right));
    CHECK(tree.IsExpanded(1) && selected() == 1);
    REQUIRE(press(input::Key::Right));
    CHECK(selected() == 10);
    // 10을 펼치고 100으로. 자식 없는 100의 오른쪽은 아무것도 하지 않는다.
    REQUIRE(press(input::Key::Right));
    CHECK(tree.IsExpanded(10) && selected() == 10);
    REQUIRE(press(input::Key::Right));
    CHECK(selected() == 100);
    REQUIRE(press(input::Key::Right));
    CHECK(selected() == 100);
    // 왼쪽: 자식 없는 100은 부모 10으로, 펼친 10은 접고, 접힌 10은 부모 1로.
    REQUIRE(press(input::Key::Left));
    CHECK(selected() == 10);
    REQUIRE(press(input::Key::Left));
    CHECK(!tree.IsExpanded(10) && selected() == 10);
    REQUIRE(press(input::Key::Left));
    CHECK(selected() == 1 && tree.IsExpanded(1));

    // Shift: 1과 모든 자손을 펼치고 접는다.
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift));
    REQUIRE(press(input::Key::Right));
    CHECK(tree.IsExpanded(1) && tree.IsExpanded(10));
    REQUIRE(press(input::Key::Left));
    CHECK(!tree.IsExpanded(1) && !tree.IsExpanded(10));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift));

    // 접힌 맨 위 항목의 왼쪽은 갈 부모가 없다 — 선택·펼침·초점이 그대로다(처리는 한다).
    REQUIRE(press(input::Key::Left));
    CHECK(selected() == 1 && !tree.IsExpanded(1));
    CHECK(app.GetFocus(0) && app.GetFocus(0)->IsWithin(tree));

    // Alt가 눌려 있으면 트리가 처리하지 않는다.
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftAlt));
    REQUIRE(press(input::Key::Right));
    CHECK(!tree.IsExpanded(1));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftAlt));

    // 행 안 단추(펼침 화살표 자리) 누름은 선택을 바꾸지 않는다. 행의 다른 자리는 고른다.
    REQUIRE(tree.SelectIndex(1));
    REQUIRE(layout());
    CHECK(selected() == 2);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = {5, 5}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {5, 5}});
    CHECK(selected() == 2);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = {50, 5}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {50, 5}});
    CHECK(selected() == 1);

    // 행에서 두 번 누르면 고른 뒤 두 번 누르기 콜백이다(UE OnMouseButtonDoubleClick — 26.11절).
    uint64 doubleClicked = 0;
    tree.SetOnItemDoubleClicked(
        Delegate<void(uint64)>::CreateLambda([&](uint64 key) noexcept { doubleClicked = key; }));
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = {50, 5}});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {50, 5}});
    CHECK(doubleClicked == 0);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = {50, 5}, .clickCount = 2});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = {50, 5}});
    CHECK(doubleClicked == 1 && selected() == 1);
    app.SetRoot({});
}

// 펼침 알림(26.10절 — UE STreeView OnExpansionChanged): 바뀐 키마다 한 번이고 같으면 없다. 모두
// 펼치기는 이미 펼친 것을 그대로 두고(합집합 — 지금 순회에 없는 키의 펼침도 남는다) 새로 펼친 것만
// 알린다. 모두 접기는 접힌 키마다, Shift 재귀는 바뀐 자손마다 알린다.
TEST(UiFramework_TreeViewReportsExpansionChanges) {
    SystemAllocator allocator;
    TreeKeySource source;
    auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TreeView& tree = *made.Value();
    Array<uint64> opened(allocator);
    Array<uint64> closed(allocator);
    uint32 lost = 0;
    tree.SetOnExpansionChanged(Delegate<void(uint64, bool)>::CreateLambda(
        [&opened, &closed, &lost](uint64 key, bool expanded) noexcept {
            if (!(expanded ? opened : closed).TryPushBack(key)) {
                ++lost;
            }
        }));
    REQUIRE(tree.SetExpanded(1, true));
    REQUIRE(tree.SetExpanded(1, true));
    REQUIRE(opened.Size() == 1);
    CHECK(opened[0] == 1);
    REQUIRE(tree.ExpandAll());
    REQUIRE(opened.Size() == 2);
    CHECK(opened[1] == 10);
    tree.CollapseAll();
    CHECK(closed.Size() == 2 && !tree.IsExpanded(1) && !tree.IsExpanded(10));
    REQUIRE(tree.SetExpandedRecursive(1, true));
    CHECK(opened.Size() == 4 && tree.IsExpanded(10));
    REQUIRE(tree.SetExpandedRecursive(1, false));
    CHECK(closed.Size() == 4);

    // 원본에 지금 없는 키(걸러진 마디)의 펼침은 모두 펼치기가 지우지 않는다.
    constexpr uint64 HiddenKey = 77;
    REQUIRE(tree.SetExpanded(HiddenKey, true));
    REQUIRE(tree.ExpandAll());
    CHECK(tree.IsExpanded(HiddenKey) && tree.IsExpanded(1));
    CHECK(lost == 0);
}

// 고른 항목의 조상 행 강조다(UE HighlightParentNodesForSelection): 켰을 때만, 보이는 조상은 트리가,
// 접혀 숨은 항목의 조상은 원본이 준다. 선택과 펼침을 따라 바뀐다.
TEST(UiFramework_TreeViewHighlightsTheAncestorsOfTheSelection) {
    class HiddenSource final : public TableRowSource {
    public:
        explicit HiddenSource(TreeKeySource& shown) noexcept : inner(shown) {
        }

        uint32 RootCount() const noexcept override {
            return inner.RootCount();
        }

        uint64 RootKey(uint32 index) const noexcept override {
            return inner.RootKey(index);
        }

        uint32 ChildCount(uint64 key) const noexcept override {
            return inner.ChildCount(key);
        }

        uint64 ChildKey(uint64 parent, uint32 index) const noexcept override {
            return inner.ChildKey(parent, index);
        }

        Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
            return inner.CreateRow(allocator);
        }

        Result<void> BindRow(Element& row, TableItem item) noexcept override {
            return inner.BindRow(row, item);
        }

        Result<void> AppendSelectionAncestors(Array<uint64>& keys) const noexcept override {
            return hidden != 0 ? keys.TryPushBack(hidden) : Result<void>::Success();
        }

        TreeKeySource& inner;
        uint64 hidden = 0;
    };

    SystemAllocator allocator;
    TreeKeySource rows;
    HiddenSource source(rows);
    Application app(allocator);
    auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TreeView& tree = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(tree.SetRowHeight(TreeTestRowHeight));
    REQUIRE(tree.ExpandAll());
    const auto area = Geometry::Root({100, 60}, {});
    // 1, 10, 100, 11, 2 차례로 강조한 행이면 1이다.
    const auto lit = [&](uint32 row) noexcept {
        PaintList list(allocator);
        if (!app.UpdatePaintCache(area, 1) || !app.BuildPaintList(area, 1, list)) {
            return false;
        }

        for (const PaintBox& box : list.Boxes()) {
            if (box.geometry.render.Apply({}).y == static_cast<float>(row) * TreeTestRowHeight &&
                box.geometry.size.y == TreeTestRowHeight &&
                box.color == app.Theme().Get(ThemeSlot::SelectParent)) {
                return true;
            }
        }

        return false;
    };
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(tree.SetItemSelection(100, true));
    CHECK(!lit(0) && !lit(1));
    tree.SetHighlightsSelectionAncestors(true);
    CHECK(lit(0) && lit(1) && !lit(2) && !lit(3) && !lit(4));

    // 형제를 고르면 그 사이의 다른 가지는 강조하지 않는다.
    REQUIRE(tree.SetItemSelection(100, false));
    REQUIRE(tree.SetItemSelection(11, true));
    CHECK(lit(0) && !lit(1) && !lit(3));
    REQUIRE(tree.SetItemSelection(11, false));
    CHECK(!lit(0));

    // 트리의 선택은 그대로인데 접힌 줄 안의 것을 밖에서 골랐다.
    source.hidden = 1;
    tree.RefreshSelectionAncestors();
    CHECK(lit(0) && !lit(1));
    tree.SetHighlightsSelectionAncestors(false);
    CHECK(!lit(0));
    app.SetRoot({});
}

// 두 번 누르기 콜백이 없으면 자식이 있는 행의 펼침을 뒤집고, 행이 없는 빈자리를 누르면 고른 것을
// 푼다(Ctrl·Shift와 끈 목록은 그대로).
TEST(UiFramework_TreeViewDoubleClickTogglesAndEmptyPressClears) {
    SystemAllocator allocator;
    TreeKeySource source;
    Application app(allocator);
    auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TreeView& tree = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(tree.SetRowHeight(TreeTestRowHeight));
    const auto area = Geometry::Root({100, 60}, {});
    const auto press = [&](float y, uint32 clicks) noexcept {
        (void)app.RoutePointer(
            {.type = PointerEventType::Down, .position = {50, y}, .clickCount = clicks});
        (void)app.RoutePointer({.type = PointerEventType::Up, .position = {50, y}});
        return static_cast<bool>(app.UpdatePaintCache(area, 1));
    };
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(press(5, 2));
    CHECK(tree.IsExpanded(1));
    REQUIRE(press(5, 2));
    CHECK(!tree.IsExpanded(1));
    // 자식이 없는 행은 고르기만 한다.
    REQUIRE(press(15, 2));
    CHECK(!tree.IsExpanded(2) && tree.IsSelected(2));

    // Ctrl을 누른 빈자리는 그대로 두고, 그냥 누르면 푼다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(press(50, 1));
    CHECK(tree.IsSelected(2));
    (void)app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl));
    tree.SetClearsSelectionOnEmptyPress(false);
    REQUIRE(press(50, 1));
    CHECK(tree.IsSelected(2));
    tree.SetClearsSelectionOnEmptyPress(true);
    REQUIRE(press(50, 1));
    CHECK(!tree.SelectedKey());
    app.SetRoot({});
}

// PageUp·PageDown은 지금 보이는 줄 수만큼 옮기고 끝에서 멈춘다.
TEST(UiFramework_ListPageKeysMoveByTheShownRows) {
    class LongSource final : public TableRowSource {
    public:
        uint32 RootCount() const noexcept override {
            return 20;
        }

        uint64 RootKey(uint32 index) const noexcept override {
            return index + 1;
        }

        Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
            return rows.CreateRow(allocator);
        }

        Result<void> BindRow(Element&, TableItem) noexcept override {
            return Result<void>::Success();
        }

        TreeKeySource rows;
    };

    SystemAllocator allocator;
    LongSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& list = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(list.SetRowHeight(TreeTestRowHeight));
    const auto area = Geometry::Root({100, 60}, {});
    const auto press = [&](input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
        return static_cast<bool>(app.UpdatePaintCache(area, 1));
    };
    REQUIRE(app.UpdatePaintCache(area, 1));
    const uint64 page = list.RowCount();
    REQUIRE(page >= 6 && page < 10);
    REQUIRE(list.SelectIndex(0));
    REQUIRE(app.SetFocus(0, made.Value()));
    REQUIRE(press(input::Key::PageDown));
    CHECK(list.SelectedKey().ValueOr(0) == 1 + page);
    REQUIRE(press(input::Key::PageUp));
    CHECK(list.SelectedKey().ValueOr(0) == 1);
    REQUIRE(press(input::Key::PageUp));
    CHECK(list.SelectedKey().ValueOr(0) == 1);
    for (uint32 step = 0; step < 4; ++step) {
        REQUIRE(press(input::Key::PageDown));
    }

    CHECK(list.SelectedKey().ValueOr(0) == 20);
    app.SetRoot({});
}

} // namespace rocks::ui
