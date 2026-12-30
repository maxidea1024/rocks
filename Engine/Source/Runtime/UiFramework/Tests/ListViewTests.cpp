#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/DragOperation.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

namespace {

// 초점은 받지만 누름은 처리하지 않는 행이다(목록이 올라온 누름으로 고른다 — 26.10절).
class ListTestRow final : public Element {
    ROCKS_UI_ELEMENT(ListTestRow, Element)

public:
    explicit ListTestRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

class RowSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 ChildCount(uint64 key) const noexcept override {
        return key == 1 ? 2u : 0u;
    }

    uint64 ChildKey(uint64, uint32 index) const noexcept override {
        return cycle ? 1u : index + 100u;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<ListTestRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        ++created;
        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        ++bound;
        onBind.ExecuteIfBound();
        return Result<void>::Success();
    }

    void SetRowSelected(Element&, TableItem item, bool selected) noexcept override {
        if (selected) {
            lastSelection = item.key;
        }
    }

    // 행 묶기 안에서 부르는 시험 고리다(배치 중 다시 채우기 — 26.10절).
    Delegate<void()> onBind{};
    uint64 lastSelection = 0;
    uint32 roots = 1000000;
    uint32 created = 0;
    uint32 bound = 0;
    bool cycle = false;
};

// 행 끌기 시험 연산이다.
class ListRowDragOperation final : public DragOperation {
    ROCKS_UI_DRAG_OPERATION(ListRowDragOperation, DragOperation)
};

// 원하는 높이를 가진 행이다(Measured 시험 — 항목마다 높이가 다르다).
class SizedRow final : public Element {
    ROCKS_UI_ELEMENT(SizedRow, Element)

public:
    explicit SizedRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {10, height};
    }

    float height = 0;
    uint32 kind = 0;
};

// 키 k(1부터)의 행 높이가 (k % 3 == 0 ? 50 : 20)이고, 키가 5의 배수면 종류 1인 원본이다.
class SizedSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 RowKind(const TableItem& item) const noexcept override {
        return item.key % 5 == 0 ? 1u : 0u;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator&) noexcept override {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::Unsupported);
    }

    Result<SharedPtr<Element>> CreateRowOfKind(uint32 kind,
                                               Allocator& allocator) noexcept override {
        auto row = SharedPtr<SizedRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        row.Value()->kind = kind;
        ++created[kind];
        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        auto& sized = StaticElementCast<SizedRow>(row);
        if (sized.kind != RowKind(item)) {
            ++wrongKind;
        }

        sized.height = item.key % 3 == 0 ? tall : 20.0f;
        sized.InvalidateLayout();
        return Result<void>::Success();
    }

    uint32 roots = 30;
    float tall = 50;
    uint32 created[2]{};
    uint32 wrongKind = 0;
};

} // namespace

TEST(UiFramework_ListRecyclesVisibleRowsAndReleasesFocus) {
    SystemAllocator allocator;
    RowSource source;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(20));
    app.SetRoot(view.Value());
    auto viewport = Geometry::Root({100, 60}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(list.RowCount() == 3 && source.created == 3);
    REQUIRE(app.SetFocus(0, list.ChildRefAt(0)));
    const auto middle = list.ChildRefAt(1);
    REQUIRE(list.SetScrollOffset(20));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(!app.GetFocus(0));
    CHECK(list.ChildAt(0) == middle.Get());
    CHECK(list.ItemAtRow(0).key == 2 && source.created == 3 && source.bound == 4);
    REQUIRE(list.SetScrollOffset(list.MaxScrollOffset()));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(list.ItemAtRow(2).key == source.roots && source.created == 3);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(source.bound == 7);
    app.SetRoot({});
}

// 한 줄씩 스크롤하는 동안 목록·트리의 행 작업이 항목 수와 무관하다(Docs/Design/UiToolkit 50.2절
// VirtualList): 항목 100과 100만에서 새로 만든 행·다시 쓴 행 수가 같고, 항목 수에 비례하는 다시
// 채우기(Refresh)·위치표(RebuildTops)·트리 목록(RebuildHierarchy)은 한 번도 돌지 않는다.
TEST(UiFramework_ListStatsScrollWorkIsIndependentOfItemCount) {
    constexpr uint32 ScrollSteps = 20;
    constexpr float StatsRowHeight = 20;
    struct ScrollRun {
        ListViewStats stats;
        bool ok = false;
    };
    const auto run = [](uint32 roots, bool tree) noexcept {
        SystemAllocator allocator;
        RowSource source;
        source.roots = roots;
        Application app(allocator);
        SharedPtr<ListView> view;
        if (tree) {
            auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
            view = made ? SharedPtr<ListView>(made.Value()) : SharedPtr<ListView>();
        } else {
            auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
            view = made ? made.Value() : SharedPtr<ListView>();
        }

        ScrollRun result;
        if (!view || !view->SetRowHeight(StatsRowHeight)) {
            return result;
        }

        app.SetRoot(view);
        const auto viewport = Geometry::Root({100, 60}, {});
        bool ok = static_cast<bool>(app.UpdatePaintCache(viewport, 1));
        // 첫 채우기(트리 목록 만들기·처음 행)는 항목 수에 비례해도 된다 — 스크롤만 본다.
        view->ResetStats();
        for (uint32 step = 1; ok && step <= ScrollSteps; ++step) {
            ok = view->SetScrollOffset(step * StatsRowHeight) && app.UpdatePaintCache(viewport, 1);
        }

        result.stats = view->Stats();
        result.ok = ok;
        app.SetRoot({});
        return result;
    };

    constexpr bool StatsViews[] = {false, true};
    for (const bool tree : StatsViews) {
        const ScrollRun small = run(100, tree);
        const ScrollRun large = run(1000000, tree);
        REQUIRE(small.ok && large.ok);
        CHECK(small.stats.rowsCreated == 0 && large.stats.rowsCreated == 0);
        CHECK(small.stats.rowsReused == ScrollSteps && large.stats.rowsReused == ScrollSteps);
        CHECK(large.stats.refreshes == 0 && large.stats.topRebuilds == 0 &&
              large.stats.hierarchyRebuilds == 0);
        CHECK(small.stats.refreshes == 0 && small.stats.hierarchyRebuilds == 0);
    }
}

namespace {

// 키가 base+1부터 roots개인 창 원본이다(끝에 덧붙이고 앞을 버리는 로그 — RefreshItems 시험).
// UpdateRow는 키로 내용이 정해지는 원본처럼 같은 키면 다시 묶지 않고 센다.
class WindowedSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return base + index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<ListTestRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        ++bound;
        return Result<void>::Success();
    }

    Result<void> UpdateRow(Element& row, TableItem previous, TableItem item) noexcept override {
        ++updated;
        return previous.key == item.key ? Result<void>::Success() : BindRow(row, item);
    }

    uint64 base = 0;
    uint32 roots = 10;
    uint32 bound = 0;
    uint32 updated = 0;
};

} // namespace

// RefreshItems는 같은 키의 붙은 행을 남기고 새 항목만 묶는다(Docs/Design/UiToolkit 50.6절 — UE
// RequestListRefresh). 목록 번호만 바뀐 행은 UpdateRow, 없어진 키의 행은 반납이다. Refresh는
// 모두 다시 묶는다(UE RebuildList).
TEST(UiFramework_ListRefreshItemsKeepsRowsOfSurvivingKeys) {
    constexpr float WindowRowHeight = 20;
    SystemAllocator allocator;
    WindowedSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(WindowRowHeight));
    app.SetRoot(made.Value());
    const auto viewport = Geometry::Root({100, WindowRowHeight * 3}, {});
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(view.RowCount() == 3);
    CHECK(view.ItemAtRow(0).key == 8 && view.ItemAtRow(2).key == 10);

    // 끝에 하나 덧붙임(앞 버림 없음): 남은 두 행은 번호도 같아 알리지 않고, 새 행 하나만 묶는다.
    view.ResetStats();
    uint32 bound = source.bound;
    source.roots = 11;
    view.RefreshItems();
    CHECK(view.IsRefreshPending());
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(view.RowCount() == 3);
    CHECK(view.ItemAtRow(0).key == 9 && view.ItemAtRow(2).key == 11);
    CHECK(source.bound == bound + 1 && source.updated == 0);
    CHECK(view.Stats().rowsKept == 2 && view.Stats().itemRefreshes == 1);
    CHECK(view.Stats().refreshes == 0 && view.Stats().rowsCreated == 0);

    // 앞 하나를 버리고 끝에 하나 덧붙임: 남은 두 행은 목록 번호만 바뀌어 UpdateRow(다시 묶지 않음).
    bound = source.bound;
    source.base = 1;
    view.RefreshItems();
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ItemAtRow(0).key == 10 && view.ItemAtRow(2).key == 12);
    CHECK(view.ItemAtRow(0).listIndex == 8);
    CHECK(source.bound == bound + 1 && source.updated == 2);
    CHECK(view.Stats().rowsKept == 4 && view.Stats().refreshes == 0);

    // Refresh는 같은 키도 모두 다시 묶는다.
    bound = source.bound;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(source.bound == bound + 3 && view.Stats().rowsKept == 4);

    // 보이던 키가 모두 사라지면 남길 행이 없다 — 모두 반납하고 새로 묶는다(키 101–111).
    bound = source.bound;
    source.base = 100;
    view.RefreshItems();
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(view.RowCount() == 3);
    CHECK(view.ItemAtRow(0).key == 109 && view.ItemAtRow(2).key == 111);
    CHECK(source.bound == bound + 3);
    CHECK(view.Stats().rowsKept == 4 && view.Stats().rowsCreated == 0);
    app.SetRoot({});
}

// 남은 거리는 마지막 배치의 값이다: 배치 전 0, 맨 위에서 최대, 끝에서 0이고, 항목을 더하면 다음
// 배치부터 늘어난다(UE STableViewBase::GetScrollDistanceRemaining).
TEST(UiFramework_ListScrollDistanceRemaining) {
    constexpr float WindowRowHeight = 20;
    SystemAllocator allocator;
    WindowedSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(WindowRowHeight));
    CHECK(view.ScrollDistanceRemaining() == 0);
    app.SetRoot(made.Value());
    const auto viewport = Geometry::Root({100, WindowRowHeight * 3}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ScrollDistanceRemaining() == WindowRowHeight * 7);
    REQUIRE(view.SetScrollOffset(WindowRowHeight));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ScrollDistanceRemaining() == WindowRowHeight * 6);
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ScrollDistanceRemaining() == 0);

    source.roots = 11;
    view.RefreshItems();
    CHECK(view.ScrollDistanceRemaining() == 0);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ScrollDistanceRemaining() == WindowRowHeight);

    // 목록이 화면보다 짧으면 넘길 것이 없다.
    source.roots = 2;
    view.RefreshItems();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ScrollDistanceRemaining() == 0);
    app.SetRoot({});
}

namespace {

// 키 배열을 그대로 내놓는 원본이다(순서를 바꿔 RefreshItems의 행 이동을 본다).
class ReorderedKeySource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return count;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return keys[index];
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<ListTestRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        ++bound;
        return Result<void>::Success();
    }

    Result<void> UpdateRow(Element&, TableItem, TableItem) noexcept override {
        ++updated;
        return Result<void>::Success();
    }

    uint64 keys[4] = {1, 2, 3, 4};
    uint32 count = 4;
    uint32 bound = 0;
    uint32 updated = 0;
};

} // namespace

// RefreshItems는 순서가 바뀐 키의 행도 남긴다(Docs/Design/UiToolkit 53.7.2절 3항 — UE
// ReGenerateItems의 항목 → 행 map): 행을 떼지 않고 자식 자리만 옮기며(rowsMoved) 다시 묶지
// 않는다. 초점을 가진 행은 옮긴 뒤에도 초점을 쥔다. 빠진 키의 행만 반납하고 새 키만 묶는다.
TEST(UiFramework_ListRefreshItemsMovesReorderedRows) {
    constexpr float ReorderRowHeight = 20;
    constexpr usize ReorderRows = 4;
    SystemAllocator allocator;
    ReorderedKeySource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(ReorderRowHeight));
    app.SetRoot(made.Value());
    const auto viewport = Geometry::Root({100, ReorderRowHeight * ReorderRows}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(view.RowCount() == ReorderRows);
    SharedPtr<Element> rows[ReorderRows];
    for (usize row = 0; row < ReorderRows; ++row) {
        rows[row] = view.ChildRefAt(row);
    }

    REQUIRE(app.SetFocus(0, rows[0]));

    // 역순: 네 행 모두 남고 셋을 옮긴다(맨 끝 행은 나머지가 앞으로 옮겨져 자리를 잡는다).
    view.ResetStats();
    const uint32 bound = source.bound;
    source.keys[0] = 4;
    source.keys[1] = 3;
    source.keys[2] = 2;
    source.keys[3] = 1;
    view.RefreshItems();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(view.RowCount() == ReorderRows);
    for (usize row = 0; row < ReorderRows; ++row) {
        CHECK(view.ChildAt(row) == rows[ReorderRows - 1 - row].Get());
        CHECK(view.ItemAtRow(row).key == ReorderRows - row);
    }

    CHECK(view.Stats().rowsKept == ReorderRows && view.Stats().rowsMoved == 3);
    CHECK(source.bound == bound && view.Stats().rowsCreated == 0);
    CHECK(app.GetFocus(0) == rows[0]);

    // 하나를 빼고 새 키를 넣으며 순서도 바꾼다: 빠진 키(3)의 행만 반납하고 새 키(9)만 묶는다.
    view.ResetStats();
    source.keys[0] = 1;
    source.keys[1] = 9;
    source.keys[2] = 4;
    source.keys[3] = 2;
    view.RefreshItems();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(view.ChildAt(0) == rows[0].Get() && view.ChildAt(2) == rows[3].Get() &&
          view.ChildAt(3) == rows[1].Get());
    CHECK(view.ItemAtRow(1).key == 9);
    CHECK(source.bound == bound + 1 && view.Stats().rowsKept == 3);
    CHECK(app.GetFocus(0) == rows[0]);
    app.SetRoot({});
}

// RefreshItems는 번호로 쥔 상태를 키로 이어 간다(Docs/Design/UiToolkit 50.6절 — UE는 항목을
// 쥔다): 앞 항목이 빠져도 범위 기준·키보드 자리는 같은 항목이고, 누르고 있던 행의 클릭은 놓을 때
// 그대로 알린다. 보던 맨 위 항목은 같은 자리에 남는다(글이 밀리지 않는다).
TEST(UiFramework_ListRefreshItemsKeepsKeyedStateAndScrollPlace) {
    constexpr float KeyedRowHeight = 10;
    SystemAllocator allocator;
    WindowedSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(KeyedRowHeight));
    view.SetSelectionMode(ListSelectionMode::Multi);
    uint64 clicked = 0;
    view.SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([&clicked](uint64 key) noexcept { clicked = key; }));
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({80, KeyedRowHeight * 3}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));

    // 키 2를 눌러 고른다(범위 기준 키 2). 한 줄 내려 키 2–4를 보이고 키 2 행을 누른 채 둔다.
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 12}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 12}, 0}));
    REQUIRE(view.SetScrollOffset(KeyedRowHeight));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.ItemAtRow(0).key == 2);
    clicked = 0;
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 5}, 0}));

    // 키 1이 빠진다: 키 2가 맨 위 자리에 남고(위치 0), 누름은 이어져 놓으면 키 2를 알린다.
    source.base = 1;
    view.RefreshItems();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() == 0 && view.ItemAtRow(0).key == 2);
    CHECK(view.RangeAnchorKey() == Optional<uint64>(2));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 5}, 0}));
    CHECK(clicked == 2 && view.Stats().refreshes == 0);

    // Shift 누름(키 4)은 기준 키 2의 새 번호(0)부터 고른다 — 키 2–4.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 25}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 25}, 0}));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(view.SelectedKeys().Size() == 3 && view.IsSelected(2) && view.IsSelected(4));

    // 키 2가 또 빠진다: 키보드 자리(키 4)는 새 번호 1이라 아래 이동은 키 5를 고른다.
    REQUIRE(app.SetFocus(0, view));
    source.base = 2;
    view.RefreshItems();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ItemAtRow(0).key == 3);
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(5));

    // 기준 키가 빠지면 기준은 비고, 끝을 요청한 동안에는 위치를 옮기지 않는다.
    REQUIRE(view.SetRangeAnchorKey(3));
    source.base = 5;
    view.RefreshItems();
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.RangeAnchorKey() && view.ItemAtRow(2).key == 15);
    app.SetRoot({});
}

// RefreshItems 뒤 배치 전에 온 입력도 붙은 행의 키로 지금 번호를 쓴다(50.6절 — 입력 처리기 안의
// 다시 채움 뒤 같은 프레임 입력): Shift 범위가 키 기준이고, 항목 목록에서 빠진 행의 누름은
// 무시하며(배열 밖을 읽지 않는다), 행 초점의 아래 이동은 초점 행의 새 번호에서 시작한다.
TEST(UiFramework_ListInputBeforeArrangeUsesKeysAfterRefreshItems) {
    constexpr float EarlyRowHeight = 10;
    SystemAllocator allocator;
    WindowedSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(EarlyRowHeight));
    view.SetSelectionMode(ListSelectionMode::Multi);
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({80, EarlyRowHeight * 3}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    const auto press = [&app](float y) noexcept {
        return app.RoutePointer({PointerEventType::Down, {2, y}, 0}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, {2, y}, 0}).IsOk();
    };

    // 키 2를 고른 뒤 키 1이 빠진다. 배치 없이 Shift로 셋째 행(아직 키 3)을 누르면 키 2–3이다.
    REQUIRE(press(15));
    source.base = 1;
    view.RefreshItems();
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(press(25));
    CHECK(view.SelectedKeys().Size() == 2 && view.IsSelected(2) && view.IsSelected(3));

    // 항목이 줄어 셋째 행의 키 3이 빠지면 그 누름은 무시한다.
    source.roots = 1;
    view.RefreshItems();
    REQUIRE(press(25));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(view.SelectedKeys().Size() == 2);

    // 행 초점(키 3)이 있는 채로 키 2가 빠지면 아래 이동은 키 3의 새 번호(0)에서 키 4로 간다.
    source.roots = 10;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.ItemAtRow(1).key == 3);
    REQUIRE(app.SetFocus(0, view.ChildRefAt(1)));
    source.base = 2;
    view.RefreshItems();
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(4));
    app.SetRoot({});
}

// 행 묶기 콜백이 배치 중에 모델을 줄이고 다시 채우기를 요청해도 그 배치는 지금 항목 수 안에서
// 끝나고, 다시 채우기는 배치 뒤로 미뤄져 다음 배치에 적용된다(Docs/Design/UiToolkit 26.10절).
// 트리의 ExpandAll도 배치 중이면 다음 다시 채우기로 미룬다.
TEST(UiFramework_ListRefreshDuringArrangeIsDeferredToTheNextArrange) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 10;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& list = *made.Value();
    REQUIRE(list.SetRowHeight(20));
    app.SetRoot(made.Value());
    const auto viewport = Geometry::Root({100, 100}, {});
    bool shrunk = false;
    source.onBind = Delegate<void()>::CreateLambda([&]() noexcept {
        if (!shrunk) {
            shrunk = true;
            source.roots = 2;
            list.Refresh();
        }
    });
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(shrunk && list.IsRefreshPending() && list.RowCount() == 2);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(!list.IsRefreshPending() && list.RowCount() == 2 && list.ItemAtRow(1).key == 2);
    app.SetRoot({});

    RowSource treeSource;
    treeSource.roots = 3;
    auto madeTree = SharedPtr<TreeView>::TryMake(allocator, allocator, treeSource);
    REQUIRE(madeTree);
    TreeView& tree = *madeTree.Value();
    REQUIRE(tree.SetRowHeight(20));
    app.SetRoot(madeTree.Value());
    bool expandAsked = false;
    bool expandAccepted = false;
    treeSource.onBind = Delegate<void()>::CreateLambda([&]() noexcept {
        if (!expandAsked) {
            expandAsked = true;
            expandAccepted = static_cast<bool>(tree.ExpandAll());
        }
    });
    // 그 배치는 펼치기 전 세 항목이고, 다음 배치가 1의 두 자식까지 다섯 항목이다.
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(expandAccepted && tree.RowCount() == 3 && tree.IsRefreshPending());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(tree.IsExpanded(1) && tree.RowCount() == 5 && tree.ItemAtRow(1).key == 100);
    app.SetRoot({});
}

// 목록·메뉴는 생성자에서 Application을 받지 않고 붙은 트리의 Application을 쓴다(Docs/Design/
// UiToolkit 26.3절 — 탭을 다른 창으로 옮겨도 그 창의 Application이 초점을 받는다).
TEST(UiFramework_ListAndMenuUseTheApplicationOfTheirCurrentTree) {
    SystemAllocator allocator;
    RowSource source;
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    auto anchor = SharedPtr<MenuAnchor>::TryMake(allocator, allocator);
    REQUIRE(made && anchor);
    // 붙지 않은 anchor는 초점 줄 Application이 없다.
    CHECK(anchor.Value()->OpenFocused().Error() == ErrorCode::NotReady);
    ListView& list = *made.Value();
    REQUIRE(list.SetRowHeight(10));
    const auto area = Geometry::Root({100, 30}, {});
    Application first(allocator);
    first.SetRoot(made.Value());
    REQUIRE(first.UpdatePaintCache(area, 1));
    first.SetRoot({});
    // 다른 Application으로 옮기면 그쪽이 이동 초점을 받는다.
    Application second(allocator);
    second.SetRoot(made.Value());
    REQUIRE(second.UpdatePaintCache(area, 1));
    REQUIRE(list.NavigateToIndex(1, 0));
    REQUIRE(second.UpdatePaintCache(area, 1));
    CHECK(second.GetFocus(0).Get() == list.ChildAt(1));
    CHECK(!first.GetFocus(0));
    second.SetRoot({});
}

TEST(UiFramework_ListNavigationRealizesOnlyRequestedRowsAndKeepsSelectionByKey) {
    SystemAllocator allocator;
    RowSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    auto& list = *made.Value();
    app.SetRoot(made.Value());
    REQUIRE(list.SetRowHeight(10));
    const auto area = Geometry::Root({100, 30}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(list.NavigateToIndex(500, 0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(list.ItemAtRow(2).key == 501);
    CHECK(app.GetFocus(0).Get() == list.ChildAt(2));
    // 목록 안 이동은 늘 Navigation이다(외곽선이 보인다 — UE NavigateToWidget).
    CHECK(app.GetFocusCause(0) == FocusCause::Navigation);
    CHECK(list.SelectedKey() && *list.SelectedKey() == 501 && source.lastSelection == 501);
    CHECK(source.created == 3);
    list.SetSelectOnNavigation(false);
    REQUIRE(list.NavigateToIndex(2, 0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(app.GetFocus(0).Get() == list.ChildAt(0));
    CHECK(list.SelectedKey() && *list.SelectedKey() == 501);
    list.SetPointerScrolling(false);
    CHECK(!list.OnPointerEvent({.type = PointerEventType::Wheel, .position = {}, .wheel = -1})
               .handled);
    source.roots = 100;
    list.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!list.SelectedKey());
    app.SetRoot({});
}

TEST(UiFramework_MultiSelectionSurvivesRecyclingAndReportsAlignedScroll) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 100;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    auto& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    const auto area = Geometry::Root({80, 30}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    uint32 changes = 0;
    uint64 clicked = 0;
    view.SetOnItemClicked(
        Delegate<void(uint64)>::CreateLambda([&clicked](uint64 key) noexcept { clicked = key; }));
    view.SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
        [&changes](SelectionCause) noexcept { ++changes; }));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 22}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 22}, 0}));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(view.SelectedKeys().Size() == 3 && view.IsSelected(2) && changes == 2 && clicked == 3);
    REQUIRE(view.SetItemSelection(2, false));
    view.SetScrollIntoViewAlignment(ScrollIntoViewAlignment::Center);
    uint64 reported = 0;
    view.SetOnItemScrolledIntoView(
        Delegate<void(uint64)>::CreateLambda([&reported](uint64 key) noexcept { reported = key; }));
    REQUIRE(view.ScrollIndexIntoView(50));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(reported == 51 && view.ItemAtRow(1).key == 51 && source.created == 3);
    CHECK(!view.IsItemVisible(1) && view.IsSelected(1) && view.IsSelected(3));
    // 한 번만의 맞춤은 다음 요청에 남지 않는다.
    REQUIRE(view.ScrollIndexIntoView(60, ScrollIntoViewAlignment::Start));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ItemAtRow(0).key == 61);
    REQUIRE(view.ScrollIndexIntoView(50));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ItemAtRow(1).key == 51);
    REQUIRE(view.ScrollIndexIntoView(0));
    view.CancelScrollIntoView();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.IsItemVisible(51) && reported == 51);
    source.roots = 1;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(1));
    app.SetRoot({});
}

// 선택 알림 까닭(Docs/Design/UiToolkit 26.10절 — UE ESelectInfo): 행 누름은 Pointer, 키 이동은
// Navigation, Ctrl+A는 Key, 공개 API와 다시 채움 정리는 Direct다.
TEST(UiFramework_ListSelectionNotificationCarriesCause) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 10;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    auto& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    const auto area = Geometry::Root({80, 30}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    uint32 changes = 0;
    SelectionCause last = SelectionCause::Count;
    view.SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
        [&changes, &last](SelectionCause cause) noexcept {
            ++changes;
            last = cause;
        }));

    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    CHECK(changes == 1 && last == SelectionCause::Pointer && view.IsSelected(1));

    // Ctrl 토글 누름도 Pointer다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 12}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 12}, 0}));
    CHECK(changes == 2 && last == SelectionCause::Pointer && view.SelectedKeys().Size() == 2);

    // Ctrl+A는 Key다(행 초점에서 목록으로 올라온다).
    REQUIRE(app.SetFocus(0, view.ChildRefAt(0)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::A)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::A)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));
    CHECK(changes == 3 && last == SelectionCause::Key && view.SelectedKeys().Size() == 10);

    REQUIRE(view.NavigateToIndex(1, 0));
    CHECK(changes == 4 && last == SelectionCause::Navigation && view.SelectedKeys().Size() == 1 &&
          view.IsSelected(2));

    // 방향키(navigation)도 Navigation이다.
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    CHECK(changes == 5 && last == SelectionCause::Navigation && view.IsSelected(3));

    // Shift 범위 누름은 Pointer다(기준 키 3 → 누른 키 1).
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(changes == 6 && last == SelectionCause::Pointer && view.SelectedKeys().Size() == 3);

    // 터치 탭(놓을 때 고름)도 Pointer다.
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 12}, 1, 0, PointerSource::Touch}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 12}, 1, 0, PointerSource::Touch}));
    CHECK(changes == 7 && last == SelectionCause::Pointer && view.SelectedKeys().Size() == 1 &&
          view.IsSelected(2));

    REQUIRE(view.SelectIndex(0));
    CHECK(changes == 8 && last == SelectionCause::Direct && view.IsSelected(1));
    REQUIRE(view.SetItemSelection(5, true));
    CHECK(changes == 9 && last == SelectionCause::Direct);
    REQUIRE(view.SelectAll());
    CHECK(changes == 10 && last == SelectionCause::Direct);

    // 다시 채움이 빠진 키를 선택에서 빼는 정리도 Direct다(바깥 선택을 따라가는 쪽이 무시한다).
    source.roots = 2;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(changes == 11 && last == SelectionCause::Direct && view.SelectedKeys().Size() == 2);

    // 선택 모드가 줄인 선택도 Direct다.
    view.SetSelectionMode(ListSelectionMode::Single);
    CHECK(changes == 12 && last == SelectionCause::Direct && view.SelectedKeys().Size() == 1);

    view.ClearSelection();
    CHECK(changes == 13 && last == SelectionCause::Direct && view.SelectedKeys().IsEmpty());
    app.SetRoot({});
}

namespace {

// 목록에 Space 누름을 바로 주고 처리했는지 돌려준다(26.10절 — 라우팅의 Accept 동작과 섞지 않게).
bool PressSpaceOnList(ListView& view, bool control, bool alt = false) noexcept {
    const input::InputEvent event = input::InputEvent::KeyDown(input::Key::Space);
    const KeyChord chord{.key = input::Key::Space, .control = control, .alt = alt};
    return view.OnKeyEvent({.user = 0, .input = event, .chord = chord}).IsHandled();
}

} // namespace

// Space 고르기·토글(Docs/Design/UiToolkit 26.10절 — UE SListView HandleSpacebarSelection): 기본은
// 꺼짐이다. 켜면 고르지 않은 자리 항목을 고르고(Multi는 더한다) 이미 골랐으면 넘긴다. Ctrl과
// SingleToggle은 뒤집고, 까닭은 Key다. None 모드와 Alt는 처리하지 않는다.
TEST(UiFramework_ListSpaceSelectsAndTogglesSelectorItem) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 10;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    auto& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    const auto area = Geometry::Root({80, 30}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    uint32 changes = 0;
    SelectionCause last = SelectionCause::Count;
    view.SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
        [&changes, &last](SelectionCause cause) noexcept {
            ++changes;
            last = cause;
        }));
    REQUIRE(app.SetFocus(0, view.ChildRefAt(0)));

    // 기본은 꺼짐이다.
    CHECK(!view.IsSelectOnSpace());
    CHECK(!PressSpaceOnList(view, false));
    CHECK(changes == 0 && view.SelectedKeys().IsEmpty());

    // 행 초점에서 올라온 Space가 자리 항목을 고른다.
    view.SetSelectOnSpace(true);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Space)));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::Space)));
    CHECK(changes == 1 && last == SelectionCause::Key && view.IsSelected(1));

    // 이미 골랐으면 처리하지 않고(부모로 올라간다) Ctrl+Space는 뒤집는다.
    CHECK(!PressSpaceOnList(view, false));
    CHECK(changes == 1 && view.IsSelected(1));
    CHECK(PressSpaceOnList(view, true));
    CHECK(changes == 2 && last == SelectionCause::Key && view.SelectedKeys().IsEmpty());

    // Multi는 더하고 범위 기준을 그 항목으로 둔다.
    REQUIRE(view.SetItemSelection(1, true));
    REQUIRE(app.SetFocus(0, view.ChildRefAt(1)));
    CHECK(PressSpaceOnList(view, false));
    CHECK(changes == 4 && last == SelectionCause::Key && view.SelectedKeys().Size() == 2 &&
          view.IsSelected(1) && view.IsSelected(2));
    CHECK(view.RangeAnchorKey() && *view.RangeAnchorKey() == 2);

    // Alt가 눌리면 처리하지 않는다.
    REQUIRE(app.SetFocus(0, view.ChildRefAt(2)));
    CHECK(!PressSpaceOnList(view, false, true));
    CHECK(!PressSpaceOnList(view, true, true));
    CHECK(changes == 4 && !view.IsSelected(3));

    // SingleToggle은 Ctrl 없이도 뒤집는다.
    view.ClearSelection();
    view.SetSelectionMode(ListSelectionMode::SingleToggle);
    const uint32 beforeToggle = changes;
    CHECK(PressSpaceOnList(view, false));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(3));
    CHECK(PressSpaceOnList(view, false));
    CHECK(changes == beforeToggle + 2 && last == SelectionCause::Key &&
          view.SelectedKeys().IsEmpty());

    // Single은 Ctrl+Space로 고르면 바꾼다(UE처럼 둘을 고르지 않는다 — 26.10절).
    view.SetSelectionMode(ListSelectionMode::Single);
    REQUIRE(view.SetItemSelection(1, true));
    CHECK(PressSpaceOnList(view, true));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(3));
    CHECK(!PressSpaceOnList(view, false));

    // None은 처리하지 않는다.
    view.SetSelectionMode(ListSelectionMode::None);
    const uint32 beforeNone = changes;
    CHECK(!PressSpaceOnList(view, false));
    CHECK(!PressSpaceOnList(view, true));
    CHECK(changes == beforeNone && view.SelectedKeys().IsEmpty());
    app.SetRoot({});
}

// Space 자리 항목에 행이 없으면 보이게 스크롤한다(UE RequestScrollIntoView — 26.10절). 이미 골라
// 넘기는 경우도 스크롤하고 범위 기준을 옮긴다.
TEST(UiFramework_ListSpaceScrollsSelectorItemIntoView) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 100;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    auto& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectOnSpace(true);
    REQUIRE(view.SetRowHeight(10));
    const auto area = Geometry::Root({80, 30}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.SetItemSelection(50, true));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.IsItemVisible(50));

    CHECK(!PressSpaceOnList(view, false));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.IsItemVisible(50) && view.IsSelected(50));
    CHECK(view.RangeAnchorKey() && *view.RangeAnchorKey() == 50);

    CHECK(PressSpaceOnList(view, true));
    CHECK(view.SelectedKeys().IsEmpty());
    app.SetRoot({});
}

constexpr uint32 ListTouchFinger = 3;

// 목록은 행 대신 누름을 잡지만 손가락 아래 행이 강조된다. 팬이 시작되면 행이 나간다
// (Docs/Design/UiToolkit 20.18절).
TEST(UiFramework_TouchHoverReachesListRows) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 80;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& list = *made.Value();
    REQUIRE(list.SetRowHeight(30));
    app.SetRoot(made.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({90, 60}, {}), 1));
    const auto touch = [&app](PointerEventType type, Vec2 at) noexcept {
        return app.RoutePointer({type, at, ListTouchFinger, 0, PointerSource::Touch});
    };
    REQUIRE(touch(PointerEventType::Down, {10, 45}));
    REQUIRE(app.HasPointerCapture(PointerSource::Touch, 0, ListTouchFinger));
    CHECK(app.IsHovered(*list.ChildAt(1)) && !app.IsHovered(*list.ChildAt(0)));
    // 문턱 안 움직임은 그대로다.
    REQUIRE(touch(PointerEventType::Move, {12, 46}));
    CHECK(app.IsHovered(*list.ChildAt(1)));
    REQUIRE(touch(PointerEventType::Move, {12, 20}));
    REQUIRE(list.ScrollOffset() > 0);
    CHECK(app.IsHovered(list) && !app.IsHovered(*list.ChildAt(0)) &&
          !app.IsHovered(*list.ChildAt(1)));
    REQUIRE(touch(PointerEventType::Up, {12, 20}));
    CHECK(!app.IsHoveredByAnyUser(list));
    app.SetRoot({});
}

TEST(UiFramework_TouchListSelectsOnTapAndLeavesSelectionAloneWhenPanning) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 80;
    Application app(allocator);
    auto widget = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(widget);
    auto& list = *widget.Value();
    REQUIRE(list.SetRowHeight(30));
    app.SetRoot(widget.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({90, 60}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {10, 45}, 1, 0, PointerSource::Touch}));
    CHECK(!list.SelectedKey());
    REQUIRE(app.RoutePointer({PointerEventType::Move, {10, 20}, 1, 0, PointerSource::Touch}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {10, 15}, 1, 0, PointerSource::Touch}));
    CHECK(!list.SelectedKey() && list.ScrollOffset() == 30);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({90, 60}, {}), 1));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {10, 45}, 2, 0, PointerSource::Touch}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {10, 45}, 2, 0, PointerSource::Touch}));
    REQUIRE(list.SelectedKey());
    CHECK(*list.SelectedKey() == 3);
    app.SetRoot({});
}

TEST(UiFramework_TilesReflowAndTreeFlattensOnlyExpandedNodes) {
    SystemAllocator allocator;
    RowSource source;
    Application app(allocator);
    auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, source);
    REQUIRE(tiles);
    REQUIRE(tiles.Value()->SetTileWidth(50));
    REQUIRE(tiles.Value()->SetRowHeight(20));
    // 막대 칸 없이 줄 나눔만 본다(막대는 38장 시험).
    tiles.Value()->SetShowScrollbar(false);
    app.SetRoot(tiles.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({150, 40}, {}), 1));
    CHECK(tiles.Value()->RowCount() == 6);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({100, 40}, {}), 1));
    CHECK(tiles.Value()->RowCount() == 4);
    source.roots = 2;
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(tree);
    app.SetRoot(tree.Value());
    auto bounds = Geometry::Root({80, 120}, {});
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(tree.Value()->RowCount() == 2);
    REQUIRE(tree.Value()->SetExpanded(1, true));
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(tree.Value()->RowCount() == 4);
    CHECK(tree.Value()->ItemAtRow(1).key == 100 && tree.Value()->ItemAtRow(2).depth == 1);
    tree.Value()->CollapseAll();
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->RowCount() == 2);
    REQUIRE(tree.Value()->ExpandAll());
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->RowCount() == 4 && tree.Value()->IsExpanded(1));
    source.cycle = true;
    tree.Value()->Refresh();
    CHECK(!app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->RowCount() == 4);
    REQUIRE(tree.Value()->SetExpanded(1, false));
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->RowCount() == 2);
    app.SetRoot({});
}

// 행 끌기(Docs/Design/RocksStrata 22.5절 ST8a5c 1 — UE STableRow): 누름이 감지를 원하고 문턱을
// 넘으면 누른 키로 부른다. 여럿 고른 중 고른 항목 누름은 놓을 때 고르고(끌기 없이 놓으면 그것만),
// 끌기가 시작되면 고른 것을 그대로 둔다. 하나만 고른 누름·수식 키 누름은 바로 고른다.
TEST(UiFramework_ListRowDragKeepsMultiSelection) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 10;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    auto operation = SharedPtr<ListRowDragOperation>::TryMake(allocator);
    REQUIRE(list && operation);
    ListView& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    REQUIRE(app.UpdatePaintCache(Geometry::Root({80, 60}, {}), 1));
    uint64 dragged = 0;
    SharedPtr<DragOperation> started = operation.Value();
    view.SetOnRowDragDetected(ListView::RowDragHandler::CreateLambda(
        [&dragged, &started](uint64 key, const PointerEvent&) noexcept {
            dragged = key;
            return PointerReply{.handled = true, .beginDrag = started};
        }));
    const auto click = [&app](Vec2 at) noexcept {
        return app.RoutePointer({PointerEventType::Down, at, 0}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, at, 0}).IsOk();
    };
    const auto controlClick = [&app, &click](Vec2 at) noexcept {
        return app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk() &&
               click(at) &&
               app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk();
    };

    // 하나만 고른 누름은 바로 고른다(Down에서).
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(1));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    REQUIRE(controlClick({2, 22}));
    CHECK(view.SelectedKeys().Size() == 2 && view.IsSelected(1) && view.IsSelected(3));

    // 고른 항목 누름은 놓을 때까지 고른 것을 두고, 끌기 없이 놓으면 그것만 고른다.
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 2);
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(1) && dragged == 0);

    // 끌기가 시작되면 누른 키로 부르고 고른 것을 그대로 둔다(놓은 뒤에도).
    REQUIRE(controlClick({2, 22}));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 22}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {12, 22}, 0}));
    CHECK(dragged == 3 && app.IsDragging(0) && view.SelectedKeys().Size() == 2);
    REQUIRE(app.RoutePointer({PointerEventType::Up, {12, 40}, 0}));
    CHECK(!app.IsDragging(0) && view.SelectedKeys().Size() == 2 && view.IsSelected(1) &&
          view.IsSelected(3));

    // 끌기를 끄면 고른 항목 누름도 바로 고른다.
    view.SetOnRowDragDetected({});
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(1));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    app.SetRoot({});
}

// 행 끌기 미룬 누름의 끝(ST8a5c 리뷰 권장 1·2): Cancel은 선택을 바꾸지 않고, capture만 잃은
// 누름은 다음 빈 자리 누름에 섞이지 않으며, handler가 끌기를 거절하면 놓을 때 누른 것만 고른다.
// Single 모드는 묶여 있어도 Down에서 바로 고른다.
TEST(UiFramework_ListRowDragDeferredPressEnds) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 3;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    REQUIRE(app.UpdatePaintCache(Geometry::Root({80, 60}, {}), 1));
    uint32 detected = 0;
    view.SetOnRowDragDetected(
        ListView::RowDragHandler::CreateLambda([&detected](uint64, const PointerEvent&) noexcept {
            ++detected;
            return PointerReply{.handled = true};
        }));
    const auto click = [&app](Vec2 at) noexcept {
        return app.RoutePointer({PointerEventType::Down, at, 0}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, at, 0}).IsOk();
    };
    const auto selectBoth = [&app, &click, &view]() noexcept {
        view.ClearSelection();
        return click({2, 2}) &&
               app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk() &&
               click({2, 22}) &&
               app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk() &&
               view.SelectedKeys().Size() == 2;
    };

    // 빈 자리 누름의 기준 결과다(미룬 누름 없이).
    REQUIRE(selectBoth());
    REQUIRE(click({2, 50}));
    const usize emptyClick = view.SelectedKeys().Size();

    // Cancel로 끝난 미룬 누름은 선택을 바꾸지 않는다.
    REQUIRE(selectBoth());
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Cancel, {2, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 2);

    // capture만 잃은 미룬 누름은 버린다 — 다음 빈 자리 누름은 기준과 같다.
    REQUIRE(selectBoth());
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    app.CancelAllPointers();
    REQUIRE(click({2, 50}));
    CHECK(view.SelectedKeys().Size() == emptyClick);

    // handler가 끌기를 거절하면(beginDrag 없음) 놓을 때 누른 것만 고른다.
    REQUIRE(selectBoth());
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, {12, 2}, 0}));
    CHECK(detected == 1 && !app.IsDragging(0) && view.SelectedKeys().Size() == 2);
    REQUIRE(app.RoutePointer({PointerEventType::Up, {12, 2}, 0}));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(1));

    // Single은 Down에서 바로 고른다.
    view.SetSelectionMode(ListSelectionMode::Single);
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 22}, 0}));
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(3));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 22}, 0}));
    app.SetRoot({});
}

// SelectAll은 Multi에서 모든 항목을 한 번에 고르고 알림은 한 번이다(Ctrl+A와 같다 — 37.3 Output Log
// Select All). 다른 모드는 InvalidArgument다.
TEST(UiFramework_ListSelectAllSelectsEveryItemOnce) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 30;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    app.SetRoot(list.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({100, 60}, {}), 1));
    CHECK(view.SelectAll().Error() == ErrorCode::InvalidArgument);
    view.SetSelectionMode(ListSelectionMode::Multi);
    uint32 changes = 0;
    view.SetOnSelectionChanged(Delegate<void(SelectionCause)>::CreateLambda(
        [&changes](SelectionCause) noexcept { ++changes; }));
    REQUIRE(view.SelectAll());
    CHECK(view.SelectedKeys().Size() == 30 && changes == 1);
    app.SetRoot({});
}

// 사용자 브랜치 보강(Docs/Design/UiToolkit 26.5절): 범위 선택 기준 키(다른 보기로 옮김 — 없는 키는
// NotFound), 타일 고정 폭(stretchToFill 거짓은 남는 폭을 나누지 않음), 트리 listIndex(펼친 순서).
TEST(UiFramework_ListRangeAnchorTileFixedWidthAndListIndex) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    app.SetRoot(list.Value());
    view.SetSelectionMode(ListSelectionMode::Multi);
    REQUIRE(view.SetRowHeight(10));
    const auto area = Geometry::Root({80, 60}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.RangeAnchorKey());
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 2}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 2}, 0}));
    REQUIRE(view.RangeAnchorKey());
    CHECK(view.RangeAnchorKey().Value() == 1);
    CHECK(view.SetRangeAnchorKey(source.roots + 100).Error() == ErrorCode::NotFound);
    CHECK(view.RangeAnchorKey().Value() == 1);
    // 기준을 5로 옮기면 Shift 누름(셋째 행, 키 3)은 3–5를 고른다.
    REQUIRE(view.SetRangeAnchorKey(5));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(app.RoutePointer({PointerEventType::Down, {2, 22}, 0}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, {2, 22}, 0}));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(view.IsSelected(3) && view.IsSelected(4) && view.IsSelected(5) && !view.IsSelected(2));

    // 타일: 늘리기(기본)는 140 폭에 두 개면 70씩, 고정이면 50 그대로다.
    auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, source);
    REQUIRE(tiles);
    REQUIRE(tiles.Value()->SetTileWidth(50));
    REQUIRE(tiles.Value()->SetRowHeight(20));
    // 막대 칸 없이 타일 폭만 본다(막대는 38장 시험).
    tiles.Value()->SetShowScrollbar(false);
    app.SetRoot(tiles.Value());
    const auto tileArea = Geometry::Root({140, 40}, {});
    REQUIRE(app.UpdatePaintCache(tileArea, 1));
    REQUIRE(tiles.Value()->RowCount() > 0);
    CHECK(tiles.Value()->ChildAt(0)->GetGeometry().size.x == 70.0f);
    REQUIRE(tiles.Value()->SetTileWidth(50, false));
    REQUIRE(app.UpdatePaintCache(tileArea, 1));
    CHECK(tiles.Value()->ChildAt(0)->GetGeometry().size.x == 50.0f);
    CHECK(tiles.Value()->SetTileWidth(0).Error() == ErrorCode::InvalidArgument);

    // 트리 listIndex는 펼친 행 순서다.
    source.roots = 2;
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(tree);
    app.SetRoot(tree.Value());
    const auto treeArea = Geometry::Root({80, 120}, {});
    REQUIRE(tree.Value()->SetExpanded(1, true));
    REQUIRE(app.UpdatePaintCache(treeArea, 1));
    CHECK(tree.Value()->ItemAtRow(2).key == 101 && tree.Value()->ItemAtRow(2).listIndex == 2);
    CHECK(tree.Value()->ItemAtRow(3).key == 2 && tree.Value()->ItemAtRow(3).listIndex == 3);
    app.SetRoot({});
}

// Measured 행은 잰 높이로 놓이고(최소 SetRowHeight), 아직 재지 않은 행은 잰 행 평균으로 스크롤
// 범위를 잡는다. 앞 행의 높이가 바뀌어도 보던 행은 화면에서 움직이지 않는다(35.2절 d3a0).
TEST(UiFramework_ListMeasuredRowsUseMeasuredHeightsAndKeepTheAnchorRow) {
    SystemAllocator allocator;
    SizedSource source;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(10));
    list.SetRowHeightMode(ListRowHeightMode::Measured);
    CHECK(list.RowHeightMode() == ListRowHeightMode::Measured);
    app.SetRoot(view.Value());
    const auto viewport = Geometry::Root({100, 100}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    // 20, 20, 50(키 3) — 셋째 행이 100 안에 걸치고 넷째(90)부터 보인다.
    REQUIRE(list.RowCount() >= 4);
    CHECK(list.ChildAt(0)->GetGeometry().size.y == 20);
    CHECK(list.ChildAt(2)->GetGeometry().size.y == 50);
    CHECK(list.ChildAt(3)->GetGeometry().WindowBounds().Value().min.y == 90);
    // 잰 행 평균이 추정 높이다.
    CHECK(list.EstimatedRowHeight() > 20 && list.EstimatedRowHeight() < 50);
    const double estimatedMax = list.MaxScrollOffset();
    CHECK(estimatedMax > 0);

    // 아래로 내린 뒤 앞 행(이미 화면 밖)의 높이를 바꾸고 다시 재면, 보던 첫 행이 같은 자리에
    // 남는다.
    REQUIRE(list.SetScrollOffset(200));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const uint64 anchorKey = list.ItemAtRow(0).key;
    const float anchorY = list.ChildAt(0)->GetGeometry().WindowBounds().Value().min.y;
    source.tall = 80;
    list.InvalidateRowHeights();
    list.Refresh();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    usize row = list.RowCount();
    for (usize i = 0; i < list.RowCount(); ++i) {
        if (list.ItemAtRow(i).key == anchorKey) {
            row = i;
        }
    }

    REQUIRE(row < list.RowCount());
    CHECK(list.ChildAt(row)->GetGeometry().WindowBounds().Value().min.y == anchorY);

    // 끝까지 내리면 마지막 행 아래가 화면 끝에 맞는다(잰 높이로 정확해진다).
    REQUIRE(list.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const auto* last = list.ChildAt(list.RowCount() - 1);
    CHECK(list.ItemAtRow(list.RowCount() - 1).key == source.roots);
    CHECK(last->GetGeometry().WindowBounds().Value().max.y == 100);
    app.SetRoot({});
}

namespace {

// 1/4 px 격자 위 높이(10–20)를 키마다 정하는 원본이다(위치 누적 트리 시험 — 격자 값이라 더하는
// 순서가 달라도 합이 같다).
class GridHeightSource final : public TableRowSource {
public:
    static float HeightOf(uint64 key) noexcept {
        constexpr uint64 GridSteps = 41;
        constexpr uint64 GridMultiplier = 37;
        constexpr float GridUnit = 0.25f;
        constexpr float GridBase = 10;
        return GridBase + static_cast<float>((key * GridMultiplier) % GridSteps) * GridUnit;
    }

    // 키 key 행의 높이다(changedKey면 changedHeight).
    float Height(uint64 key) const noexcept {
        return key == changedKey ? changedHeight : HeightOf(key);
    }

    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        // 지금 항목 수 밖을 읽으면 센다(배치 중 원본이 줄어든 시험 — 배열 원본이면 범위 밖 읽기).
        if (index >= roots) {
            ++outOfRange;
        }

        return base + index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<SizedRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        auto& sized = StaticElementCast<SizedRow>(row);
        sized.height = Height(item.key);
        sized.InvalidateLayout();
        onBind.ExecuteIfBound();
        return Result<void>::Success();
    }

    // 행 묶기 안에서 부르는 시험 고리다(배치 중 원본 줄이기 — 26.10절).
    Delegate<void()> onBind{};
    uint64 base = 0;
    uint64 changedKey = 0;
    float changedHeight = 0;
    uint32 roots = 200;
    mutable uint32 outOfRange = 0;
};

// 할당 횟수를 세는 allocator다(목록 스크롤 할당 비교).
class ListCountingAllocator final : public Allocator {
public:
    explicit ListCountingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto allocated = inner_.Allocate(bytes, alignment, tag);
        if (allocated && allocated.Value() != nullptr) {
            ++allocations;
        }

        return allocated;
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    uint64 allocations = 0;

private:
    Allocator& inner_;
};

} // namespace

// 잰 높이 목록의 위치 누적 트리(Docs/Design/UiToolkit 50.6절 UB3b): 모든 행을 잰 뒤 어느
// 오프셋에서도 첫 행·그 자리·최대 오프셋이 단순 합과 같고, 스크롤은 트리를 다시 만들지 않는다.
// 보이는 행의 높이가 바뀌면 트리만 고쳐 뒤 행 자리와 최대 오프셋이 그만큼 옮긴다.
TEST(UiFramework_ListMeasuredTopsMatchPlainSums) {
    constexpr float GridViewHeight = 100;
    constexpr double GridScrollStep = 13.25;
    constexpr float GridChangedHeight = 30;
    SystemAllocator allocator;
    GridHeightSource source;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(10));
    list.SetRowHeightMode(ListRowHeightMode::Measured);
    app.SetRoot(view.Value());
    const auto viewport = Geometry::Root({100, GridViewHeight}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));

    // 끝까지 한 번 내려 모든 행을 잰다.
    for (double offset = 0; offset <= list.MaxScrollOffset(); offset += GridScrollStep) {
        REQUIRE(list.SetScrollOffset(offset));
        REQUIRE(app.UpdatePaintCache(viewport, 1));
    }

    REQUIRE(list.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    double total = 0;
    for (uint32 i = 0; i < source.roots; ++i) {
        total += GridHeightSource::HeightOf(i + 1);
    }

    CHECK(list.MaxScrollOffset() == total - GridViewHeight);
    list.ResetStats();
    for (double offset = 0; offset <= list.MaxScrollOffset(); offset += GridScrollStep) {
        REQUIRE(list.SetScrollOffset(offset));
        REQUIRE(app.UpdatePaintCache(viewport, 1));
        // 단순 합으로 첫 행(위가 오프셋 이하인 마지막 항목)과 그 위 y를 낸다.
        uint32 first = 0;
        double top = 0;
        while (first + 1 < source.roots && top + GridHeightSource::HeightOf(first + 1) <= offset) {
            top += GridHeightSource::HeightOf(first + 1);
            ++first;
        }

        // 마지막 보이는 행은 위가 오프셋+화면 높이보다 작은 마지막 항목이다(끝은 strict).
        uint32 last = first;
        double lastTop = top;
        while (last + 1 < source.roots &&
               lastTop + GridHeightSource::HeightOf(last + 1) < offset + GridViewHeight) {
            lastTop += GridHeightSource::HeightOf(last + 1);
            ++last;
        }

        REQUIRE(list.RowCount() > 0);
        CHECK(list.ItemAtRow(0).key == first + 1);
        CHECK(list.ChildAt(0)->GetGeometry().WindowBounds().Value().min.y ==
              static_cast<float>(top - offset));
        CHECK(list.RowCount() == last - first + 1);
    }

    // 오프셋+화면 높이가 항목 GridEdgeIndex의 위에 꼭 닿으면 그 항목은 보이지 않는다.
    constexpr uint32 GridEdgeIndex = 40;
    double edgeTop = 0;
    for (uint32 i = 0; i < GridEdgeIndex; ++i) {
        edgeTop += GridHeightSource::HeightOf(i + 1);
    }

    REQUIRE(list.SetScrollOffset(edgeTop - GridViewHeight));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(list.RowCount() > 0);
    CHECK(list.ItemAtRow(list.RowCount() - 1).key == GridEdgeIndex);
    CHECK(list.Stats().topRebuilds == 0);

    // 맨 위 행의 높이를 바꾸면 트리만 고친다: 다음 행이 그만큼 내려가고 최대 오프셋이 는다.
    REQUIRE(list.SetScrollOffset(0));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const double maxBefore = list.MaxScrollOffset();
    auto& firstRow = StaticElementCast<SizedRow>(*list.ChildAt(0));
    const float delta = GridChangedHeight - firstRow.height;
    firstRow.height = GridChangedHeight;
    firstRow.InvalidateLayout();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(list.ChildAt(1)->GetGeometry().WindowBounds().Value().min.y == GridChangedHeight);
    CHECK(list.MaxScrollOffset() == maxBefore + delta);
    CHECK(list.Stats().topRebuilds == 0);

    // 항목 목록이 바뀌면(Refresh) 다시 만든다.
    source.roots = 50;
    list.Refresh();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(list.Stats().topRebuilds == 1);
    app.SetRoot({});
}

// 잰 높이 목록을 한 줄씩 내릴 때 행 작업·할당이 항목 수와 무관하다(50.6절 UB3b — VirtualList
// MeasuredList): 100·1만·100만에서 위치표 다시 만들기 0, 할당(잰 높이 표 성장 제외)이 같다.
TEST(UiFramework_ListMeasuredScrollWorkIsIndependentOfItemCount) {
    constexpr uint32 MeasuredScrollSteps = 20;
    constexpr float MeasuredStepHeight = 10;
    struct MeasuredRun {
        ListViewStats stats;
        uint64 allocations = 0;
        bool ok = false;
    };
    const auto run = [](uint32 roots) noexcept {
        SystemAllocator system;
        ListCountingAllocator allocator(system);
        GridHeightSource source;
        source.roots = roots;
        MeasuredRun result;
        Application app(allocator);
        auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
        if (!made || !made.Value()->SetRowHeight(MeasuredStepHeight)) {
            return result;
        }

        ListView& view = *made.Value();
        view.SetRowHeightMode(ListRowHeightMode::Measured);
        app.SetRoot(made.Value());
        const auto viewport = Geometry::Root({100, 60}, {});
        bool ok = static_cast<bool>(app.UpdatePaintCache(viewport, 1));
        view.ResetStats();
        const uint64 before = allocator.allocations;
        for (uint32 step = 1; ok && step <= MeasuredScrollSteps; ++step) {
            ok = view.SetScrollOffset(step * MeasuredStepHeight) &&
                 app.UpdatePaintCache(viewport, 1);
        }

        result.allocations = allocator.allocations - before;
        result.stats = view.Stats();
        result.ok = ok;
        app.SetRoot({});
        return result;
    };

    const MeasuredRun small = run(100);
    const MeasuredRun medium = run(10000);
    const MeasuredRun large = run(1000000);
    REQUIRE(small.ok && medium.ok && large.ok);
    const MeasuredRun* const runs[] = {&small, &medium, &large};
    for (const MeasuredRun* result : runs) {
        CHECK(result->stats.topRebuilds == 0 && result->stats.refreshes == 0);
        CHECK(result->stats.rowsCreated == small.stats.rowsCreated &&
              result->stats.rowsReused == small.stats.rowsReused);
        CHECK(result->allocations - result->stats.heightCacheGrowths ==
              small.allocations - small.stats.heightCacheGrowths);
    }

    CHECK(small.stats.rowsReused > 0);
}

// 잰 높이 목록의 RefreshItems(Docs/Design/UiToolkit 50.6절 UB3a·UB3b): 앞 항목이 빠지고 보이는
// 행 하나의 높이가 바뀌어도 위치 트리는 한 번만 다시 만들고, 보던 맨 위 행이 같은 자리에 남으며,
// 남긴 행의 새 높이는 지금 번호로 트리에 고친다(뒤 행 자리가 단순 합과 같다).
TEST(UiFramework_ListMeasuredRefreshItemsKeepsTheTopRowInPlace) {
    constexpr float RefreshViewHeight = 100;
    constexpr double RefreshScrollStep = 13.25;
    constexpr double RefreshViewOffset = 150;
    constexpr uint64 RefreshDropped = 3;
    constexpr float RefreshChangedHeight = 30;
    SystemAllocator allocator;
    GridHeightSource source;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(10));
    list.SetRowHeightMode(ListRowHeightMode::Measured);
    app.SetRoot(view.Value());
    const auto viewport = Geometry::Root({100, RefreshViewHeight}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    for (double offset = 0; offset <= list.MaxScrollOffset(); offset += RefreshScrollStep) {
        REQUIRE(list.SetScrollOffset(offset));
        REQUIRE(app.UpdatePaintCache(viewport, 1));
    }

    REQUIRE(list.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(list.SetScrollOffset(RefreshViewOffset));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(list.RowCount() > 2);
    const uint64 topKey = list.ItemAtRow(0).key;
    const float topY = list.ChildAt(0)->GetGeometry().WindowBounds().Value().min.y;

    // 키 1–3이 빠지고(남은 키 4–200은 모두 잰 것) 둘째 행의 높이가 바뀐다.
    double dropped = 0;
    for (uint64 key = 1; key <= RefreshDropped; ++key) {
        dropped += GridHeightSource::HeightOf(key);
    }

    list.ResetStats();
    source.base = RefreshDropped;
    source.roots -= static_cast<uint32>(RefreshDropped);
    source.changedKey = list.ItemAtRow(1).key;
    source.changedHeight = RefreshChangedHeight;
    list.RefreshItems();
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(list.RowCount() > 2);
    CHECK(list.ItemAtRow(0).key == topKey);
    CHECK(list.ChildAt(0)->GetGeometry().WindowBounds().Value().min.y == topY);
    CHECK(list.ScrollOffset() == RefreshViewOffset - dropped);
    CHECK(list.ChildAt(2)->GetGeometry().WindowBounds().Value().min.y ==
          list.ChildAt(1)->GetGeometry().WindowBounds().Value().min.y + RefreshChangedHeight);
    CHECK(list.Stats().topRebuilds == 1 && list.Stats().refreshes == 0);
    CHECK(list.Stats().rowsKept > 0 && list.Stats().itemRefreshes == 1);

    // 고친 트리가 단순 합과 같다(스크롤은 다시 만들지 않는다).
    for (double offset = 0; offset <= list.MaxScrollOffset(); offset += RefreshScrollStep * 7) {
        REQUIRE(list.SetScrollOffset(offset));
        REQUIRE(app.UpdatePaintCache(viewport, 1));
        uint32 first = 0;
        double top = 0;
        while (first + 1 < source.roots && top + source.Height(source.base + first + 1) <= offset) {
            top += source.Height(source.base + first + 1);
            ++first;
        }

        REQUIRE(list.RowCount() > 0);
        CHECK(list.ItemAtRow(0).key == source.base + first + 1);
        CHECK(list.ChildAt(0)->GetGeometry().WindowBounds().Value().min.y ==
              static_cast<float>(top - offset));
    }

    CHECK(list.Stats().topRebuilds == 1);
    app.SetRoot({});
}

// 잰 높이 목록이 요청 항목으로 스크롤하는 배치 중 행 묶기 콜백이 원본을 줄여도(26.10절) 배치는
// 원본의 지금 항목 수 밖을 읽지 않고, 미룬 다시 채우기가 다음 배치에 적용된다(50.6절 UB3b —
// 높이는 번호 대신 키로 찾는다).
TEST(UiFramework_ListMeasuredRequestSurvivesSourceShrinkDuringArrange) {
    constexpr uint32 ShrinkRequested = 150;
    constexpr uint32 ShrinkRoots = 10;
    SystemAllocator allocator;
    GridHeightSource source;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(10));
    list.SetRowHeightMode(ListRowHeightMode::Measured);
    app.SetRoot(view.Value());
    const auto viewport = Geometry::Root({100, 100}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(list.ScrollIndexIntoView(ShrinkRequested));
    bool shrunk = false;
    source.onBind = Delegate<void()>::CreateLambda([&]() noexcept {
        if (!shrunk) {
            shrunk = true;
            source.roots = ShrinkRoots;
            list.Refresh();
        }
    });
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(shrunk && list.IsRefreshPending());
    CHECK(source.outOfRange == 0);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(!list.IsRefreshPending() && list.RowCount() > 0);
    CHECK(list.ItemAtRow(list.RowCount() - 1).key == ShrinkRoots);
    CHECK(source.outOfRange == 0);
    app.SetRoot({});
}

namespace {

// 키 1 아래 자식 수가 바뀌는 트리 원본이다(뿌리 키 1부터, 자식 키 100부터 — TreeView RefreshItems
// 시험). UpdateRow는 같은 키면 다시 묶지 않는다.
class GrowingTreeSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    uint32 ChildCount(uint64 key) const noexcept override {
        return key == 1 ? children : 0u;
    }

    uint64 ChildKey(uint64, uint32 index) const noexcept override {
        return index + 100u;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<ListTestRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        ++bound;
        return Result<void>::Success();
    }

    Result<void> UpdateRow(Element& row, TableItem previous, TableItem item) noexcept override {
        return previous.key == item.key ? Result<void>::Success() : BindRow(row, item);
    }

    uint32 roots = 5;
    uint32 children = 2;
    uint32 bound = 0;
};

} // namespace

// TreeView RefreshItems(Docs/Design/UiToolkit 50.6절 UB3a): 펼친 노드 아래 자식이 생기거나 빠져도
// 붙은 행을 남기고 보던 맨 위 항목이 같은 자리에 남는다. 키로 쥔 범위 기준은 원본의 뿌리 번호가
// 아니라 펼친 행 목록의 번호로 옮긴다(Shift 범위가 키 기준).
TEST(UiFramework_TreeRefreshItemsKeepsRowsAndKeyedStateOfExpandedRows) {
    constexpr float TreeRowHeight = 10;
    constexpr uint32 TreeVisibleRows = 4;
    SystemAllocator allocator;
    GrowingTreeSource source;
    Application app(allocator);
    auto made = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TreeView& tree = *made.Value();
    REQUIRE(tree.SetRowHeight(TreeRowHeight));
    tree.SetSelectionMode(ListSelectionMode::Multi);
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({80, TreeRowHeight * TreeVisibleRows}, {});
    const auto press = [&app](float y) noexcept {
        return app.RoutePointer({PointerEventType::Down, {2, y}, 0}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, {2, y}, 0}).IsOk();
    };

    // 펼친 행은 1, 100, 101, 2, 3, 4, 5다. 셋 내려 키 2–5를 보이고 키 3을 고른다(범위 기준 키 3).
    REQUIRE(tree.SetExpanded(1, true));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(tree.SetScrollOffset(TreeRowHeight * 3));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(tree.ItemAtRow(0).key == 2);
    REQUIRE(press(15));
    REQUIRE(tree.RangeAnchorKey() == Optional<uint64>(3));

    // 키 1 아래에 자식 102가 생긴다: 키 2가 맨 위 자리에 남고(오프셋 40), 붙은 행 넷을 다시 묶지
    // 않고 남긴다.
    tree.ResetStats();
    const uint32 bound = source.bound;
    source.children = 3;
    tree.RefreshItems();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(tree.ItemAtRow(0).key == 2 && tree.ScrollOffset() == TreeRowHeight * 4);
    CHECK(tree.Stats().rowsKept == TreeVisibleRows && tree.Stats().refreshes == 0);
    CHECK(source.bound == bound);

    // Shift로 키 5(넷째 행)를 누르면 기준 키 3의 펼친 행 번호(5)부터 고른다 — 키 3–5.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(press(35));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftShift)));
    CHECK(tree.SelectedKeys().Size() == 3 && tree.IsSelected(3) && tree.IsSelected(5));

    // 자식이 하나로 줄면 키 2가 위 자리에 남고(오프셋 20) 선택·기준은 키로 남는다.
    source.children = 1;
    tree.RefreshItems();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(tree.ItemAtRow(0).key == 2 && tree.ScrollOffset() == TreeRowHeight * 2);
    CHECK(tree.SelectedKeys().Size() == 3 && tree.RangeAnchorKey() == Optional<uint64>(3));
    app.SetRoot({});
}

// 행 종류마다 반납 행을 따로 모아 같은 종류에만 다시 쓴다(35.2절).
TEST(UiFramework_ListReusesRowsOnlyOfTheSameKind) {
    SystemAllocator allocator;
    SizedSource source;
    source.roots = 200;
    Application app(allocator);
    auto view = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(view);
    auto& list = *view.Value();
    REQUIRE(list.SetRowHeight(20));
    app.SetRoot(view.Value());
    const auto viewport = Geometry::Root({100, 100}, {});
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    for (double offset = 0; offset < 2000; offset += 30) {
        REQUIRE(list.SetScrollOffset(offset));
        REQUIRE(app.UpdatePaintCache(viewport, 1));
    }

    CHECK(source.wrongKind == 0);
    CHECK(source.created[1] >= 1);
    // 스크롤하며 계속 새로 만들지 않는다(보이는 수 + 종류 차이만큼).
    CHECK(source.created[0] + source.created[1] < 20);
    // 여러 열 목록은 Measured를 쓰지 않는다.
    auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, source);
    REQUIRE(tiles);
    REQUIRE(tiles.Value()->SetTileWidth(20));
    tiles.Value()->SetRowHeightMode(ListRowHeightMode::Measured);
    CHECK(tiles.Value()->Arrange(viewport).Error() == ErrorCode::InvalidArgument);
    app.SetRoot({});
}

// 목록 막대(38장 LS1): Auto는 넘칠 때만 보이고 Reserve 칸만큼 행 폭이 준다. 손잡이 크기·위치는
// 보이는 높이·위치다. 막대를 끌면 스크롤하고, 휠·ScrollIntoView 뒤 손잡이가 따라온다. Always는 늘
// 보이고, 끄면 칸도 막대도 없다. 흐려짐 정책은 목록에서 InvalidArgument다.
TEST(UiFramework_ListScrollBarFollowsOverflowAndScrolls) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 3;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    app.SetRoot(list.Value());
    const auto area = Geometry::Root({100, 50}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.GetScrollBar());
    CHECK(!view.IsScrollbarVisible() && view.RowAreaWidth() == 100.0f);
    CHECK(view.ItemAtRow(0).key == 1 && view.ChildAt(0)->GetGeometry().size.x == 100.0f);

    source.roots = 20;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    ScrollBar& bar = *view.GetScrollBar();
    // 막대 칸은 두께 + 기본 여백 2·2다(UE SScrollBar DefaultUniformPadding).
    const float thickness = bar.GetStyle().thickness;
    const float slot = thickness + DefaultMetricValue(ScrollBarPaddingMetric) * 2;
    CHECK(view.IsScrollbarVisible() && bar.GetVisibility() == Visibility::Visible);
    CHECK(view.RowAreaWidth() == 100.0f - slot);
    CHECK(view.ChildAt(0)->GetGeometry().size.x == 100.0f - slot);
    CHECK(bar.GetGeometry().layout.tx ==
          100.0f - DefaultMetricValue(ScrollBarPaddingMetric) - thickness);
    CHECK(bar.GetGeometry().layout.ty == DefaultMetricValue(ScrollBarPaddingMetric));
    CHECK(bar.GetGeometry().size.y == 50.0f - DefaultMetricValue(ScrollBarPaddingMetric) * 2);
    // 손잡이: 50 / 200 = 0.25, 맨 위.
    CHECK(bar.ThumbSize() == 0.25f && bar.Offset() == 0.0f);
    // 목록을 끝으로 옮기면 배치 때 손잡이가 따라온다.
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(bar.Offset() == 0.75f);
    // 막대 끌기(트랙 맨 위를 누르고 끌면 그 위치)로 목록이 스크롤한다.
    const Geometry& track = bar.GetGeometry();
    const Vec2 top = track.render.Apply({thickness * 0.5f, 1});
    REQUIRE(app.RoutePointer({PointerEventType::Down, top}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, top}));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() < view.MaxScrollOffset());
    // 손잡이를 끌어 내리면(누른 채 이동) 목록이 따라간다.
    const double before = view.ScrollOffset();
    const float trackLength = bar.GetGeometry().size.y;
    const Vec2 grab = bar.GetGeometry().render.Apply(
        {thickness * 0.5f, (bar.Offset() + bar.ThumbSize() * 0.5f) * trackLength});
    const Vec2 lower = bar.GetGeometry().render.Apply({thickness * 0.5f, trackLength - 1});
    REQUIRE(app.RoutePointer({PointerEventType::Down, grab}));
    REQUIRE(app.RoutePointer({PointerEventType::Move, lower}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, lower}));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() > before);

    // Overlay는 칸을 두지 않는다. Always는 넘치지 않아도 보인다. 끄면 막대가 없다.
    view.SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.RowAreaWidth() == 100.0f && view.IsScrollbarVisible());
    source.roots = 3;
    view.Refresh();
    REQUIRE(view.SetScrollBarVisibility(ScrollBarVisibility::Always));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.IsScrollbarVisible() && bar.ThumbSize() == 1.0f);
    view.SetShowScrollbar(false);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.IsScrollbarVisible() && bar.GetVisibility() == Visibility::Hidden);
    CHECK(view.SetScrollBarVisibility(ScrollBarVisibility::OnHover).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(view.RowCount() == 3);
    app.SetRoot({});
}

// 휠 스크롤·트리 펼침 뒤 배치에서 손잡이가 목록을 따른다(38.2).
TEST(UiFramework_ListScrollBarFollowsWheelAndExpansion) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    app.SetRoot(list.Value());
    const auto area = Geometry::Root({100, 50}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.GetScrollBar());
    CHECK(view.OnPointerEvent({.type = PointerEventType::Wheel, .position = {}, .wheel = -1})
              .handled);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() > 0);
    CHECK(view.GetScrollBar()->Offset() == static_cast<float>(view.ScrollOffset() / 200.0));

    // Ctrl+휠은 바깥에 넘긴다(타일 크기 바꾸기 — UE STableViewBase).
    const double scrolled = view.ScrollOffset();
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)));
    CHECK(!view.OnPointerEvent({.type = PointerEventType::Wheel, .position = {}, .wheel = -1})
               .handled);
    CHECK(view.ScrollOffset() == scrolled);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)));

    // 펼치기 전 4행(40)은 넘치지 않는다. 1을 펼치면 6행(60)이라 막대가 보이고 손잡이는 50/60이다.
    source.roots = 4;
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(tree);
    REQUIRE(tree.Value()->SetRowHeight(10));
    app.SetRoot(tree.Value());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!tree.Value()->IsScrollbarVisible());
    REQUIRE(tree.Value()->SetExpanded(1, true));
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(tree.Value()->GetScrollBar());
    CHECK(tree.Value()->IsScrollbarVisible());
    CHECK(tree.Value()->GetScrollBar()->ThumbSize() == 50.0f / 60.0f);
    // 행은 막대를 건드리지 않는다 — 행은 보이는 만큼이고 막대는 그 뒤 마지막 자식이다.
    CHECK(tree.Value()->RowCount() + 1 == tree.Value()->ChildCount());
    CHECK(tree.Value()->ChildAt(tree.Value()->ChildCount() - 1) == tree.Value()->GetScrollBar());
    app.SetRoot({});
}

// 막대 여백은 테마 키 "ScrollBar.Padding"을 따르고 명시 값이 이기며, 비우면 테마로 돌아간다
// (Docs/Design/UiToolkit 42.7절 UWS2c1).
TEST(UiFramework_ListScrollBarPaddingFollowsTheme) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core);
    app.SetStyleRegistry(registry.Value());
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    REQUIRE(view.SetScrollbarThickness(6));
    app.SetRoot(list.Value());
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root({100, 50}, {}), 1));
    };
    REQUIRE(frame());
    const float padding = DefaultMetricValue(ScrollBarPaddingMetric);
    CHECK(view.RowAreaWidth() == 100.0f - 6 - 2 * padding);
    REQUIRE(core->Set<float>(ScrollBarPaddingMetric.name, 5.0f));
    REQUIRE(frame());
    CHECK(view.GetScrollbarPadding() == Vec4(5, 5, 5, 5));
    CHECK(view.RowAreaWidth() == 100.0f - 6 - 10);
    REQUIRE(view.SetScrollbarPadding(Vec4(1, 1, 1, 1)));
    REQUIRE(core->Set<float>(ScrollBarPaddingMetric.name, 6.0f));
    REQUIRE(frame());
    CHECK(view.GetScrollbarPadding() == Vec4(1, 1, 1, 1));
    REQUIRE(view.SetScrollbarPadding({}));
    REQUIRE(frame());
    CHECK(view.GetScrollbarPadding() == Vec4(6, 6, 6, 6));
    CHECK(view.RowAreaWidth() == 100.0f - 6 - 12);
    app.SetRoot({});
}

// 막대 두께·여백(ScrollView와 같은 이름): Reserve 칸은 두께 + 왼·오른 여백이고, 막대는 여백 안쪽
// 오른쪽 끝이다. 음수·유한하지 않은 값은 거부한다.
TEST(UiFramework_ListScrollBarThicknessAndPadding) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(list);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    REQUIRE(view.SetScrollbarThickness(6));
    REQUIRE(view.SetScrollbarPadding(Vec4(3, 2, 5, 4)));
    app.SetRoot(list.Value());
    const auto area = Geometry::Root({100, 50}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.GetScrollBar());
    const ScrollBar& bar = *view.GetScrollBar();
    CHECK(view.RowAreaWidth() == 100.0f - 14.0f);
    CHECK(view.ChildAt(0)->GetGeometry().size.x == 86.0f);
    CHECK(bar.GetGeometry().size.x == 6.0f && bar.GetGeometry().size.y == 44.0f);
    CHECK(bar.GetGeometry().layout.tx == 89.0f && bar.GetGeometry().layout.ty == 2.0f);
    CHECK(view.SetScrollbarThickness(-1).Error() == ErrorCode::InvalidArgument);
    CHECK(view.SetScrollbarPadding(Vec4(-1, 0, 0, 0)).Error() == ErrorCode::InvalidArgument);
    CHECK(view.SetScrollbarThickness(platform::PlatformMath::Infinity<float>()).Error() ==
          ErrorCode::InvalidArgument);
    app.SetRoot({});
}

// 바깥 막대(UE ExternalScrollbar): 안쪽 막대를 쓰지 않고 그 막대의 상태를 맞추며, 그 막대의 끌기가
// 목록을 스크롤한다. 비우면 안쪽 막대로 돌아간다.
TEST(UiFramework_ListExternalScrollBar) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    auto external = SharedPtr<ScrollBar>::TryMake(allocator, allocator);
    REQUIRE(list && external);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    view.SetExternalScrollBar(external.Value());
    app.SetRoot(list.Value());
    const auto area = Geometry::Root({100, 50}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.GetScrollBar() == external.Value().Get());
    CHECK(view.RowAreaWidth() == 100.0f && view.IsScrollbarVisible());
    CHECK(external.Value()->ThumbSize() == 0.25f);
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(external.Value()->Offset() == 0.75f);
    // 바깥 막대 끌기(쓰는 쪽이 놓은 막대 — 여기서는 직접 배치)가 목록을 스크롤한다.
    ScrollBar& outer = *external.Value();
    REQUIRE(outer.Arrange(Geometry::Root({8, 50}, {})));
    const Vec2 outerTop = outer.GetGeometry().render.Apply({4, 1});
    CHECK(outer.OnPointerEvent({PointerEventType::Down, outerTop}).handled);
    CHECK(outer.OnPointerEvent({PointerEventType::Up, outerTop}).handled);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() < view.MaxScrollOffset());
    // 끄면 바깥 막대도 보이지 않는다(보이기는 쓰는 쪽이 IsScrollbarVisible로 따른다).
    view.SetShowScrollbar(false);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.IsScrollbarVisible());
    view.SetShowScrollbar(true);
    view.SetExternalScrollBar({});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.GetScrollBar() != external.Value().Get() && view.IsScrollbarVisible());
    // 끊은 막대를 끌어도 목록은 움직이지 않는다(OnScrolled를 비웠다).
    REQUIRE(view.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(area, 1));
    const double end = view.ScrollOffset();
    CHECK(outer.OnPointerEvent({PointerEventType::Down, outerTop}).handled);
    CHECK(outer.OnPointerEvent({PointerEventType::Up, outerTop}).handled);
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.ScrollOffset() == end);
    // 안쪽 → 바깥으로 바꾸면 안쪽 막대가 숨고 칸이 0이다.
    view.SetExternalScrollBar(external.Value());
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.RowAreaWidth() == 100.0f);
    CHECK(view.ChildAt(view.ChildCount() - 1)->GetVisibility() == Visibility::Hidden);
    app.SetRoot({});
    // 목록이 먼저 사라져도 바깥 막대 끌기는 끊겼다(해제 뒤 호출 없음).
    list.Value().Reset();
    CHECK(outer.OnPointerEvent({PointerEventType::Down, outerTop}).handled);
}

// 막대를 만들기 전에 끄면 막대 칸·막대가 없고, 다시 켜면 생긴다. 열 머리는 막대 칸만큼 오른쪽을
// 비운다(UE SetAssociatedVerticalScrollBar). Overlay 막대 위 누름은 행을 고르지 않는다.
TEST(UiFramework_ListScrollBarToggleHeaderAndOverlayPress) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 20;
    Application app(allocator);
    auto list = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    auto header = SharedPtr<HeaderRow>::TryMake(allocator, allocator, SharedPtr<TextShaper>{});
    REQUIRE(list && header);
    ListView& view = *list.Value();
    REQUIRE(view.SetRowHeight(10));
    view.SetShowScrollbar(false);
    view.SetHeaderRow(header.Value());
    app.SetRoot(list.Value());
    const auto area = Geometry::Root({100, 50}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.GetScrollBar() && view.RowAreaWidth() == 100.0f &&
          view.RowCount() == view.ChildCount());
    CHECK(header.Value()->GetScrollBarReserve() == 0.0f);
    view.SetShowScrollbar(true);
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.GetScrollBar());
    CHECK(view.IsScrollbarVisible() && view.RowCount() + 1 == view.ChildCount());
    CHECK(header.Value()->GetScrollBarReserve() == 100.0f - view.RowAreaWidth());
    CHECK(header.Value()->SetScrollBarReserve(-1).Error() == ErrorCode::InvalidArgument);

    // Overlay: 행은 막대 밑까지 가고, 막대 위를 눌러도 막대 밑 행은 골라지지 않는다.
    view.SetSelectionMode(ListSelectionMode::Single);
    view.SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    REQUIRE(view.SetScrollBarVisibility(ScrollBarVisibility::Always));
    source.roots = 3;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.RowAreaWidth() == 100.0f && header.Value()->GetScrollBarReserve() == 0.0f);
    const ScrollBar& bar = *view.GetScrollBar();
    REQUIRE(bar.ThumbSize() == 1.0f);
    const Vec2 onBar = bar.GetGeometry().render.Apply({1, 3});
    REQUIRE(app.RoutePointer({PointerEventType::Down, onBar}));
    REQUIRE(app.RoutePointer({PointerEventType::Up, onBar}));
    CHECK(!view.SelectedKey());
    view.SetHeaderRow({});
    app.SetRoot({});
}

// 막대를 켠 TileView는 행 영역 폭으로 열을 나누고, 막대가 생기며 열이 줄어도 요청 항목이 보인다
// (마무리는 마지막 행 배치 뒤 — 38.5절).
TEST(UiFramework_TileScrollBarColumnsAndRequestedItem) {
    SystemAllocator allocator;
    RowSource source;
    source.roots = 4;
    Application app(allocator);
    auto tiles = SharedPtr<TileView>::TryMake(allocator, allocator, source);
    REQUIRE(tiles);
    TileView& view = *tiles.Value();
    REQUIRE(view.SetTileWidth(25));
    REQUIRE(view.SetRowHeight(20));
    app.SetRoot(tiles.Value());
    const auto area = Geometry::Root({100, 40}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    // 4개는 한 줄(4열)이라 넘치지 않는다.
    CHECK(!view.IsScrollbarVisible() && view.RowCount() == 4);
    // 13개면 넘쳐 막대 칸이 생기고 열이 3으로 준다. 마지막 항목을 요청하면 그 줄이 보인다.
    source.roots = 13;
    view.Refresh();
    REQUIRE(view.ScrollIndexIntoView(12));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.IsScrollbarVisible() && view.RowAreaWidth() < 100.0f);
    CHECK(view.IsItemVisible(13));
    app.SetRoot({});
}

} // namespace rocks::ui
