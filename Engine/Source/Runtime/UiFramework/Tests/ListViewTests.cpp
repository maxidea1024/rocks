#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Lists/ListView.h>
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
    CHECK(list.ChildCount() == 3 && source.created == 3);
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
    CHECK(shrunk && list.IsRefreshPending() && list.ChildCount() == 2);
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(!list.IsRefreshPending() && list.ChildCount() == 2 && list.ItemAtRow(1).key == 2);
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
    CHECK(expandAccepted && tree.ChildCount() == 3 && tree.IsRefreshPending());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    CHECK(tree.IsExpanded(1) && tree.ChildCount() == 5 && tree.ItemAtRow(1).key == 100);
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
    view.SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; }));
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
    app.SetRoot(tiles.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root({150, 40}, {}), 1));
    CHECK(tiles.Value()->ChildCount() == 6);
    REQUIRE(app.UpdatePaintCache(Geometry::Root({100, 40}, {}), 1));
    CHECK(tiles.Value()->ChildCount() == 4);
    source.roots = 2;
    auto tree = SharedPtr<TreeView>::TryMake(allocator, allocator, source);
    REQUIRE(tree);
    app.SetRoot(tree.Value());
    auto bounds = Geometry::Root({80, 120}, {});
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(tree.Value()->ChildCount() == 2);
    REQUIRE(tree.Value()->SetExpanded(1, true));
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    REQUIRE(tree.Value()->ChildCount() == 4);
    CHECK(tree.Value()->ItemAtRow(1).key == 100 && tree.Value()->ItemAtRow(2).depth == 1);
    tree.Value()->CollapseAll();
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->ChildCount() == 2);
    REQUIRE(tree.Value()->ExpandAll());
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->ChildCount() == 4 && tree.Value()->IsExpanded(1));
    source.cycle = true;
    tree.Value()->Refresh();
    CHECK(!app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->ChildCount() == 4);
    REQUIRE(tree.Value()->SetExpanded(1, false));
    REQUIRE(app.UpdatePaintCache(bounds, 1));
    CHECK(tree.Value()->ChildCount() == 2);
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
    view.SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; }));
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
    app.SetRoot(tiles.Value());
    const auto tileArea = Geometry::Root({140, 40}, {});
    REQUIRE(app.UpdatePaintCache(tileArea, 1));
    REQUIRE(tiles.Value()->ChildCount() > 0);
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
    REQUIRE(list.ChildCount() >= 4);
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
    usize row = list.ChildCount();
    for (usize i = 0; i < list.ChildCount(); ++i) {
        if (list.ItemAtRow(i).key == anchorKey) {
            row = i;
        }
    }

    REQUIRE(row < list.ChildCount());
    CHECK(list.ChildAt(row)->GetGeometry().WindowBounds().Value().min.y == anchorY);

    // 끝까지 내리면 마지막 행 아래가 화면 끝에 맞는다(잰 높이로 정확해진다).
    REQUIRE(list.ScrollToEnd());
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    REQUIRE(app.UpdatePaintCache(viewport, 1));
    const auto* last = list.ChildAt(list.ChildCount() - 1);
    CHECK(list.ItemAtRow(list.ChildCount() - 1).key == source.roots);
    CHECK(last->GetGeometry().WindowBounds().Value().max.y == 100);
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

} // namespace rocks::ui
