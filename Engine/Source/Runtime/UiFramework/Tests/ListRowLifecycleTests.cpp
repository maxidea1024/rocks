#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Lists/TileView.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {
namespace {

constexpr float LifecycleRowHeight = 10;
constexpr uint32 LifecycleRows = 100;
// 키가 이 값으로 나눈 나머지 LifecycleBlockedRemainder면 고를 수 없다(키 2·5·8 …).
constexpr uint64 LifecycleBlockedPeriod = 3;
constexpr uint64 LifecycleBlockedRemainder = 2;

// 초점을 받는 빈 행이다.
class LifecycleRow final : public Element {
    ROCKS_UI_ELEMENT(LifecycleRow, Element)

public:
    explicit LifecycleRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }
};

// 행을 만들고·버린 수와, 고를 수 없는 항목(키 2·5·8 …)·행(blockedRow)을 정하는 원본이다.
class LifecycleRowSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return LifecycleRows;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<LifecycleRow>::TryMake(allocator, allocator);
        if (!row) {
            return Result<SharedPtr<Element>>::Failure(row.Error());
        }

        ++created;
        return Result<SharedPtr<Element>>::Success(Move(row.Value()));
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }

    void ReleaseRow(Element&, TableItem) noexcept override {
        ++released;
    }

    void DiscardRow(Element&) noexcept override {
        ++discarded;
    }

    bool IsItemSelectable(TableItem item) const noexcept override {
        return item.key % LifecycleBlockedPeriod != LifecycleBlockedRemainder &&
               item.key < blockedFrom;
    }

    bool IsRowSelectable(Element&, TableItem item) noexcept override {
        return item.key != blockedRow;
    }

    uint64 blockedRow = 0;
    // 이 키부터 뒤는 모두 고를 수 없다(navigation 경계 탈출 시험).
    uint64 blockedFrom = ~uint64(0);
    uint32 created = 0;
    uint32 released = 0;
    uint32 discarded = 0;
};

} // namespace

// 반납 보관 행을 버릴 때(보관 수 줄임·ReleaseAllRows) 원본이 DiscardRow를 받는다(Docs/Design/
// UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.1절 3항). 만든 행은 결국 모두 버려진다.
TEST(UiFramework_ListDiscardsSpareRowsThroughSource) {
    SystemAllocator allocator;
    LifecycleRowSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(LifecycleRowHeight));
    app.SetRoot(made.Value());
    const auto tall = Geometry::Root({80, LifecycleRowHeight * 6}, {});
    REQUIRE(app.UpdatePaintCache(tall, 1));
    REQUIRE(view.RowCount() >= 6);
    CHECK(source.discarded == 0);

    // 보이는 행이 줄면 남는 행은 반납 보관되고, 보관은 보이는 행 수까지만 남아 나머지를 버린다.
    const auto shortArea = Geometry::Root({80, LifecycleRowHeight * 2}, {});
    REQUIRE(app.UpdatePaintCache(shortArea, 1));
    REQUIRE(view.RowCount() >= 2 && view.RowCount() < 6);
    CHECK(source.discarded > 0 && source.discarded == source.created - 2 * view.RowCount());

    // 명시 해제는 보이는 행을 반납하고 보관 행까지 모두 버린다.
    view.ReleaseAllRows();
    CHECK(source.discarded == source.created);
    app.SetRoot({});
}

// 고를 수 없는 항목(원본 IsItemSelectable)은 navigation이 건너뛰고 범위·SelectIndex가 고르지
// 않는다. 고를 수 없는 행(IsRowSelectable)은 붙을 때 선택이 풀린다(UE
// OnIsItemSelectableOrNavigable· IsListItemSelectable — 53.7.1절 8항).
TEST(UiFramework_ListSkipsUnselectableItems) {
    SystemAllocator allocator;
    LifecycleRowSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(LifecycleRowHeight));
    view.SetSelectionMode(ListSelectionMode::Multi);
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({80, LifecycleRowHeight * 4}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));

    // 키 2(번호 1)는 고를 수 없다: SelectIndex는 아무것도 고르지 않는다.
    REQUIRE(view.SelectIndex(1));
    CHECK(view.SelectedKeys().IsEmpty());

    // 키 1에서 아래로 가면 키 2를 건너뛰고 키 3을 고른다.
    REQUIRE(view.SelectIndex(0));
    REQUIRE(app.SetFocus(0, view));
    REQUIRE(view.NavigateToIndex(0, 0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(3));

    // 그 방향에 고를 수 있는 항목이 없으면 처리하지 않아 초점이 목록 밖으로 나간다(UE 경계 탈출).
    source.blockedFrom = 4;
    CHECK(!view.OnNavigation(0, FocusDirection::Down).handled);
    CHECK(view.SelectedKeys().Size() == 1 && view.IsSelected(3));
    source.blockedFrom = ~uint64(0);

    // 전체 선택은 고를 수 없는 키를 뺀다(100개 중 키 2·5·…·98 — 33개).
    REQUIRE(view.SelectAll());
    CHECK(view.SelectedKeys().Size() == LifecycleRows - LifecycleRows / LifecycleBlockedPeriod);
    CHECK(!view.IsSelected(2) && view.IsSelected(4));

    // 키 4 행이 고를 수 없게 바뀌고 다시 붙으면 선택이 풀린다.
    source.blockedRow = 4;
    view.Refresh();
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(!view.IsSelected(4) && view.IsSelected(1));
    app.SetRoot({});
}

// 타일 목록도 같은 규칙이다: 오른쪽 이동이 고를 수 없는 타일을 건너뛴다.
TEST(UiFramework_TileSkipsUnselectableItems) {
    constexpr float LifecycleTileWidth = 20;
    SystemAllocator allocator;
    LifecycleRowSource source;
    Application app(allocator);
    auto made = SharedPtr<TileView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    TileView& view = *made.Value();
    REQUIRE(view.SetRowHeight(LifecycleRowHeight));
    REQUIRE(view.SetTileWidth(LifecycleTileWidth, false));
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({LifecycleTileWidth * 4, LifecycleRowHeight * 3}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(view.SelectIndex(0));
    REQUIRE(app.SetFocus(0, view));
    REQUIRE(view.NavigateToIndex(0, 0));
    REQUIRE(app.UpdatePaintCache(area, 1));
    CHECK(view.OnNavigation(0, FocusDirection::Right).handled);
    CHECK(view.IsSelected(3));
    app.SetRoot({});
}

// 목록이 방향키로 초점을 옮긴 뒤 스크롤 요청을 남기지 않는다(Docs/Design/UiToolkit 53.20절 5항).
// 남으면 다음 배치가 알림을 또 내고, 다음 방향키가 지금 초점이 아니라 옛 행에서 출발한다.
TEST(UiFramework_ListKeyMoveLeavesNoScrollRequest) {
    SystemAllocator allocator;
    LifecycleRowSource source;
    Application app(allocator);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(LifecycleRowHeight));
    int scrolled = 0;
    view.SetOnItemScrolledIntoView(
        Delegate<void(uint64)>::CreateLambda([&scrolled](uint64) noexcept { ++scrolled; }));
    app.SetRoot(made.Value());
    const auto area = Geometry::Root({80, LifecycleRowHeight * 10}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(app.SetFocus(0, view.ChildRefAt(0)));
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    REQUIRE(app.UpdatePaintCache(area, 1));
    // 번호 1(키 2)은 고를 수 없어 번호 2로 간다.
    CHECK(app.GetFocus(0).Get() == view.ChildAt(2));
    CHECK(scrolled == 1);
    // 높이가 달라져 다시 배치해도 알림은 그대로다.
    const auto taller = Geometry::Root({80, LifecycleRowHeight * 11}, {});
    REQUIRE(app.UpdatePaintCache(taller, 1));
    CHECK(scrolled == 1);

    // 옮긴 바로 뒤 다른 행에 초점을 주면 거기서 출발한다(번호 5 다음은 6).
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    REQUIRE(app.UpdatePaintCache(taller, 1));
    REQUIRE(app.SetFocus(0, view.ChildRefAt(5)));
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    REQUIRE(app.UpdatePaintCache(taller, 1));
    CHECK(app.GetFocus(0).Get() == view.ChildAt(6));
    app.SetRoot({});
}

// 목록을 담은 스크롤 영역은 목록 안에서 옮긴 초점을 따라간다.
TEST(UiFramework_ScrollViewFollowsTheFocusInsideAList) {
    SystemAllocator allocator;
    LifecycleRowSource source;
    Application app(allocator);
    auto scroll = SharedPtr<ScrollView>::TryMake(allocator, allocator);
    auto stack = SharedPtr<StackPanel>::TryMake(allocator, allocator, StackDirection::Vertical);
    auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
    REQUIRE(scroll && stack && made);
    ListView& view = *made.Value();
    REQUIRE(view.SetRowHeight(LifecycleRowHeight));
    // 보이는 높이 40에 행 여섯 개 높이의 목록 하나다.
    REQUIRE(stack.Value()->TryAddSlot(
        made.Value(), {.minSize = LifecycleRowHeight * 6, .maxSize = LifecycleRowHeight * 6}));
    REQUIRE(scroll.Value()->TryAddChild(stack.Value()));
    app.SetRoot(scroll.Value());
    const auto area = Geometry::Root({80, LifecycleRowHeight * 4}, {});
    REQUIRE(app.UpdatePaintCache(area, 1));
    REQUIRE(scroll.Value()->GetMaxScrollOffset() == LifecycleRowHeight * 2);
    REQUIRE(app.SetFocus(0, view.ChildRefAt(3)));
    CHECK(view.OnNavigation(0, FocusDirection::Down).handled);
    REQUIRE(app.UpdatePaintCache(area, 1));
    // 번호 4(키 5)는 고를 수 없어 번호 5(자리 50-60)로 간다.
    CHECK(app.GetFocus(0).Get() == view.ChildAt(5));
    CHECK(scroll.Value()->GetScrollOffset() == LifecycleRowHeight * 2);
    app.SetRoot({});
}

} // namespace rocks::ui
