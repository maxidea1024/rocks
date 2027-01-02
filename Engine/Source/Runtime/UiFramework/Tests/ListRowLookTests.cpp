#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/CacheRoot.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

// 목록이 칠하는 행 바탕과 물려주는 글자색, 창 기본 전경색, 초점·올림 경로 알림을 본다(Docs/Design/
// UiToolkit 53.16절).

namespace rocks::ui::row_look_tests {

constexpr Vec2 LookViewport{100, 80};
constexpr float LookRowHeight = 20;
// 행이 물려받은 전경색으로 칠하는 표식의 크기다(행 바탕과 크기로 가른다).
constexpr Vec2 InkSize{3, 3};

// 초점을 받고, 물려받은 전경색으로 작은 상자를 그리는 행이다.
class InkRow final : public Element {
    ROCKS_UI_ELEMENT(InkRow, Element)

public:
    explicit InkRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    bool SupportsKeyboardFocus() const noexcept override {
        return true;
    }

    // 지연 그리기로 바꾼다(물려받은 색이 지연 경로로도 오는지 본다).
    void Defer() noexcept {
        SetPaintDeferral(PaintDeferral::Content);
    }

    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override {
        return list.TryAddBox(
            {GetGeometry().MakeChild(InkSize, {}, {}, {}), list.ForegroundColor(), layer});
    }
};

class InkRowSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return roots;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<InkRow>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(Move(row.Value()))
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> BindRow(Element&, TableItem) noexcept override {
        return Result<void>::Success();
    }

    bool IsItemSelectable(TableItem item) const noexcept override {
        return item.key != heading;
    }

    uint32 roots = 4;
    // 고를 수 없는 항목의 키다(0이면 없음).
    uint64 heading = 0;
};

// 목록 하나를 띄우고 y에 놓인 행의 바탕과 표식 색을 읽는 시험대다.
struct LookBench {
    SystemAllocator allocator;
    InkRowSource source;
    Application app{allocator};
    SharedPtr<ListView> view;

    bool Make(uint32 roots = 4) noexcept {
        source.roots = roots;
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
        if (!host || !made || !made.Value()->SetRowHeight(LookRowHeight) ||
            !host.Value()->TryAddChild(made.Value())) {
            return false;
        }

        view = made.Value();
        app.SetRoot(host.Value());
        return Frame();
    }

    ~LookBench() noexcept {
        app.SetRoot({});
    }

    bool Frame() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1));
    }

    // 캐시 갱신과 처음부터 그린 결과가 같은 상자를 내는지 함께 본다.
    Optional<LinearColor> Find(float y, bool ink) noexcept {
        auto cached = app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1);
        PaintList full(allocator);
        if (!cached || !app.BuildPaintList(Geometry::Root(LookViewport, {}), 1, full)) {
            return {};
        }

        const Optional<LinearColor> first = FindIn(cached.Value()->List(), y, ink);
        const Optional<LinearColor> second = FindIn(full, y, ink);
        return first == second ? first : Optional<LinearColor>{};
    }

    static Optional<LinearColor> FindIn(const PaintList& list, float y, bool ink) noexcept {
        for (const PaintBox& box : list.Boxes()) {
            const Vec2 at = box.geometry.render.Apply({});
            const bool mark = box.geometry.size == InkSize;
            if (at.y == y && at.x == 0 && mark == ink) {
                return box.color;
            }
        }

        return {};
    }

    bool Row(float y, ThemeSlot slot) noexcept {
        const Optional<LinearColor> color = Find(y, false);
        return color && *color == app.Theme().Get(slot);
    }

    bool Ink(float y, ThemeSlot slot) noexcept {
        const Optional<LinearColor> color = Find(y, true);
        return color && *color == app.Theme().Get(slot);
    }

    bool Move(Vec2 at) noexcept {
        return app.RoutePointer({PointerEventType::Move, at}) && Frame();
    }
};

TEST(UiFramework_ListPaintsRowsWithTheTableRowStyle) {
    LookBench bench;
    REQUIRE(bench.Make());
    CHECK(bench.Row(0, ThemeSlot::Recessed) && bench.Row(20, ThemeSlot::Recessed));
    CHECK(bench.Ink(0, ThemeSlot::Foreground));

    // 초점 없는 선택은 옅고, 글자는 밝아진다. 다른 행은 그대로다.
    REQUIRE(bench.view->SetItemSelection(2, true));
    REQUIRE(bench.Frame());
    CHECK(bench.Row(20, ThemeSlot::SelectInactive) && bench.Row(0, ThemeSlot::Recessed));
    CHECK(bench.Ink(20, ThemeSlot::ForegroundHover) && bench.Ink(0, ThemeSlot::Foreground));

    // 목록이 초점을 쥐면 짙어진다. 행 안의 요소로 옮기거나 나가면 옅어진다.
    REQUIRE(bench.app.SetFocus(0, *bench.view));
    CHECK(bench.Row(20, ThemeSlot::Select));
    REQUIRE(bench.app.SetFocus(0, *bench.view->ChildAt(3)));
    CHECK(bench.Row(20, ThemeSlot::SelectInactive));
    REQUIRE(bench.app.SetFocus(0, *bench.view));
    CHECK(bench.Row(20, ThemeSlot::Select));
    REQUIRE(bench.app.SetFocus(0, SharedPtr<Element>{}));
    CHECK(bench.Row(20, ThemeSlot::SelectInactive));

    // 올린 행만 바뀐다. 선택한 행은 올려도 선택 바탕이다. 나가면 돌아온다.
    REQUIRE(bench.Move({50, 50}));
    CHECK(bench.Row(40, ThemeSlot::SelectHover) && bench.Row(60, ThemeSlot::Recessed));
    REQUIRE(bench.Move({50, 30}));
    CHECK(bench.Row(40, ThemeSlot::Recessed) && bench.Row(20, ThemeSlot::SelectInactive));
    bench.app.ClearHover(0);
    CHECK(bench.Row(20, ThemeSlot::SelectInactive));

    // 선택을 거두면 글자색도 돌아온다.
    REQUIRE(bench.view->SetItemSelection(2, false));
    REQUIRE(bench.Frame());
    CHECK(bench.Row(20, ThemeSlot::Recessed) && bench.Ink(20, ThemeSlot::Foreground));

    // 고를 수 없는 목록의 행은 올려도 그대로다.
    bench.view->SetSelectionMode(ListSelectionMode::None);
    REQUIRE(bench.Move({50, 50}));
    CHECK(bench.Row(40, ThemeSlot::Recessed));

    // 포인터를 움직이지 않고 방식만 바꿔도 다시 그린다.
    bench.view->SetSelectionMode(ListSelectionMode::Single);
    REQUIRE(bench.Frame());
    CHECK(bench.Row(40, ThemeSlot::SelectHover));
    bench.view->SetSelectionMode(ListSelectionMode::None);
    REQUIRE(bench.Frame());
    CHECK(bench.Row(40, ThemeSlot::Recessed));
}

// 고를 수 없는 항목(묶음 제목)은 올려도 그대로다.
TEST(UiFramework_ListDoesNotLiftUnselectableItems) {
    LookBench bench;
    bench.source.heading = 2;
    REQUIRE(bench.Make());
    REQUIRE(bench.Move({50, 30}));
    CHECK(bench.Row(20, ThemeSlot::Recessed));
    REQUIRE(bench.Move({50, 50}));
    CHECK(bench.Row(40, ThemeSlot::SelectHover));
}

// 올린 행이 밀려나 다른 항목에 다시 쓰이면 올림을 가져가지 않는다. 포인터 밑의 새 행은 합성
// 이동이 찾는다.
TEST(UiFramework_ListRowHoverDoesNotTravelWithARecycledRow) {
    LookBench bench;
    REQUIRE(bench.Make(100));
    REQUIRE(bench.Move({50, 10}));
    CHECK(bench.Row(0, ThemeSlot::SelectHover));
    for (uint32 step = 1; step <= 8; ++step) {
        REQUIRE(bench.view->SetScrollOffset(step * LookRowHeight));
        REQUIRE(bench.Frame());
        for (uint32 row = 1; row < 4; ++row) {
            CHECK(bench.Row(row * LookRowHeight, ThemeSlot::Recessed));
        }

        REQUIRE(bench.app.SynthesizePointerMoves());
        REQUIRE(bench.Frame());
        CHECK(bench.Row(0, ThemeSlot::SelectHover));
    }

    // 같은 항목을 다시 묶는 새로 고침은 올림을 지킨다(깜박이지 않는다).
    bench.view->Refresh();
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::SelectHover));
}

TEST(UiFramework_ListRowLookFollowsRecycledRows) {
    LookBench bench;
    REQUIRE(bench.Make(100));
    REQUIRE(bench.view->SetItemSelection(1, true));
    REQUIRE(bench.Frame());
    CHECK(bench.Ink(0, ThemeSlot::ForegroundHover));

    // 고른 행이 밀려나 다른 항목에 다시 쓰여도 그 색을 가져가지 않는다.
    for (uint32 step = 1; step <= 8; ++step) {
        REQUIRE(bench.view->SetScrollOffset(step * LookRowHeight));
        REQUIRE(bench.Frame());
        for (uint32 row = 0; row < 4; ++row) {
            const float y = row * LookRowHeight;
            CHECK(bench.Ink(y, ThemeSlot::Foreground) && bench.Row(y, ThemeSlot::Recessed));
        }
    }

    REQUIRE(bench.view->SetScrollOffset(0));
    REQUIRE(bench.Frame());
    CHECK(bench.Ink(0, ThemeSlot::ForegroundHover) && bench.Row(0, ThemeSlot::SelectInactive));
}

TEST(UiFramework_ListRowStripesFollowTheItemNotTheScreen) {
    LookBench bench;
    REQUIRE(bench.Make(100));
    TableRowStyle style = DefaultTableRowStyle();
    style.oddRow = StyleBrush::Color(ThemeSlot::Header);
    bench.view->SetRowStyle(style);
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::Recessed) && bench.Row(20, ThemeSlot::Header));
    REQUIRE(bench.view->SetScrollOffset(LookRowHeight));
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::Header) && bench.Row(20, ThemeSlot::Recessed));
}

TEST(UiFramework_ListRowPaintingChoosesWhatTheListOwns) {
    LookBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetItemSelection(1, true));

    // 글자색만: 바탕 상자가 없다.
    bench.view->SetRowPainting(ListRowPainting::TextColor);
    REQUIRE(bench.Frame());
    CHECK(!bench.Find(0, false) && !bench.Find(20, false));
    CHECK(bench.Ink(0, ThemeSlot::ForegroundHover) && bench.Ink(20, ThemeSlot::Foreground));

    // 아무것도 안 함: 루트 전경색(흰색)이 그대로 온다.
    bench.view->SetRowPainting(ListRowPainting::None);
    REQUIRE(bench.Frame());
    const Optional<LinearColor> plain = bench.Find(0, true);
    CHECK(!bench.Find(0, false));
    CHECK((plain && *plain == LinearColor{1, 1, 1, 1}));

    bench.view->SetRowPainting(ListRowPainting::Styled);
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::SelectInactive) && bench.Ink(0, ThemeSlot::ForegroundHover));

    // 바탕 없는 스타일은 고르지 않은 행을 칠하지 않는다.
    bench.view->SetRowStyle(DefaultSimpleTableRowStyle());
    REQUIRE(bench.view->SetItemSelection(1, false));
    REQUIRE(bench.Frame());
    CHECK(!bench.Find(0, false));
}

TEST(UiFramework_ListRowStyleComesFromTheAppStyle) {
    LookBench bench;
    REQUIRE(bench.Make());
    auto registry = SharedPtr<StyleRegistry>::TryMake(bench.allocator, bench.allocator);
    auto styles = SharedPtr<StyleSet>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(registry && styles);
    TableRowStyle style = DefaultTableRowStyle();
    style.evenRow = StyleBrush::Color(ThemeSlot::Header);
    style.text = ColorRef::FromTheme(ThemeSlot::AccentGreen);
    REQUIRE(styles.Value()->Set<TableRowStyle>("TableView.Row", style));
    REQUIRE(registry.Value()->Register("RowLook", styles.Value()));
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle("RowLook"));
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::Header) && bench.Ink(0, ThemeSlot::AccentGreen));

    // 따로 준 스타일은 앱 스타일이 덮지 않는다.
    bench.view->SetRowStyle(DefaultTableRowStyle());
    bench.view->InvalidateStyles();
    REQUIRE(bench.Frame());
    CHECK(bench.Row(0, ThemeSlot::Recessed) && bench.Ink(0, ThemeSlot::Foreground));
}

TEST(UiFramework_ListRowBackgroundStopsAtAnOverlayBar) {
    LookBench bench;
    REQUIRE(bench.Make(100));
    bench.view->SetScrollBarPlacement(ScrollBarPlacement::Overlay);
    REQUIRE(bench.Frame());
    const ScrollBar* bar = bench.view->GetScrollBar();
    REQUIRE(bar != nullptr && bench.view->IsScrollbarVisible());
    const float left = bar->GetGeometry().render.Apply({}).x;
    CHECK(left < LookViewport.x);
    auto cached = bench.app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1);
    REQUIRE(cached);
    uint32 rows = 0;
    for (const PaintBox& box : cached.Value()->List().Boxes()) {
        if (box.geometry.size.y == LookRowHeight) {
            ++rows;
            CHECK(box.geometry.size.x == left);
        }
    }

    CHECK(rows >= 4);
}

// 부모가 물려준 색 위에서 자식 자신의 색이 풀린다.
TEST(UiFramework_InheritedForegroundYieldsToTheElementsOwnColor) {
    LookBench bench;
    REQUIRE(bench.Make(1));
    Element& row = *bench.view->ChildAt(0);
    bench.view->SetRowPainting(ListRowPainting::None);
    CHECK(row.GetInheritedForeground() == ColorRef{ColorSource::Foreground});
    REQUIRE(row.SetInheritedForeground(ColorRef::FromTheme(ThemeSlot::AccentRed)));
    CHECK(bench.Ink(0, ThemeSlot::AccentRed));
    REQUIRE(row.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::AccentBlue)));
    CHECK(bench.Ink(0, ThemeSlot::AccentBlue));
    REQUIRE(row.SetForegroundColor(ColorRef{ColorSource::Foreground}));
    CHECK(bench.Ink(0, ThemeSlot::AccentRed));
    CHECK(!row.SetInheritedForeground(ColorRef{static_cast<ColorSource>(99)}));
    CHECK(bench.Ink(0, ThemeSlot::AccentRed));
}

// 비활성 행과 지연해서 그리는 행도 목록이 준 색으로 그린다.
TEST(UiFramework_InheritedForegroundReachesDisabledAndDeferredRows) {
    LookBench bench;
    REQUIRE(bench.Make());
    REQUIRE(bench.view->SetItemSelection(1, true));
    REQUIRE(bench.view->SetItemSelection(2, false));
    bench.view->ChildAt(0)->SetEnabled(false);
    StaticElementCast<InkRow>(*bench.view->ChildAt(1)).Defer();
    REQUIRE(bench.Frame());

    LinearColor faded = bench.app.Theme().Get(ThemeSlot::ForegroundHover);
    faded.a *= DisabledEffectOpacity;
    const Optional<LinearColor> disabled = bench.Find(0, true);
    CHECK(disabled && *disabled == faded);
    CHECK(bench.Ink(20, ThemeSlot::Foreground));
    REQUIRE(bench.view->SetItemSelection(2, true));
    REQUIRE(bench.Frame());
    CHECK(bench.Ink(20, ThemeSlot::ForegroundHover));
}

TEST(UiFramework_ApplicationForegroundReachesTheRootContent) {
    LookBench bench;
    REQUIRE(bench.Make(1));
    bench.view->SetRowPainting(ListRowPainting::None);
    REQUIRE(bench.app.SetForegroundColor(ColorRef::FromTheme(ThemeSlot::Foreground)));
    CHECK(bench.Ink(0, ThemeSlot::Foreground));

    // 테마를 바꾸면 따라간다.
    ThemeColors theme = bench.app.Theme();
    REQUIRE(theme.Load(bench.allocator, R"({"colors":{"Foreground":"#4080C0"}})"));
    CHECK(theme.Get(ThemeSlot::Foreground) != bench.app.Theme().Get(ThemeSlot::Foreground));
    bench.app.SetTheme(theme);
    CHECK(bench.Ink(0, ThemeSlot::Foreground));

    // 물려받을 부모가 없는 소스는 거절하고 앞 색을 지킨다.
    CHECK(!bench.app.SetForegroundColor(ColorRef{ColorSource::Foreground}));
    CHECK(!bench.app.SetForegroundColor(ColorRef{ColorSource::SubduedForeground}));
    CHECK(!bench.app.SetForegroundColor(ColorRef{ColorSource::Style}));
    CHECK(bench.app.GetForegroundColor() == ColorRef::FromTheme(ThemeSlot::Foreground));
    CHECK(bench.Ink(0, ThemeSlot::Foreground));
}

// 초점 경로 알림을 세는 상자다.
class FocusCounter final : public Overlay {
    ROCKS_UI_ELEMENT(FocusCounter, Overlay)

public:
    explicit FocusCounter(Allocator& allocator) noexcept : Overlay(allocator) {
    }

    void OnFocusWithinChanged(uint32 user, bool within) noexcept override {
        Overlay::OnFocusWithinChanged(user, within);
        ++(within ? entered : left);
        lastUser = user;
    }

    void OnFocusMovedWithin(uint32 user, const Element& focused) noexcept override {
        Overlay::OnFocusMovedWithin(user, focused);
        ++moved;
        lastFocused = &focused;
    }

    void OnChildHoverChanged(Element& child) noexcept override {
        Overlay::OnChildHoverChanged(child);
        ++hovers;
    }

    uint32 entered = 0;
    uint32 left = 0;
    uint32 lastUser = 0;
    uint32 hovers = 0;
    uint32 moved = 0;
    const Element* lastFocused = nullptr;
};

TEST(UiFramework_FocusWithinSkipsMovesInsideThePath) {
    SystemAllocator allocator;
    Application app(allocator);
    auto root = SharedPtr<FocusCounter>::TryMake(allocator, allocator);
    auto left = SharedPtr<FocusCounter>::TryMake(allocator, allocator);
    auto right = SharedPtr<FocusCounter>::TryMake(allocator, allocator);
    auto first = SharedPtr<InkRow>::TryMake(allocator, allocator);
    auto second = SharedPtr<InkRow>::TryMake(allocator, allocator);
    auto other = SharedPtr<InkRow>::TryMake(allocator, allocator);
    REQUIRE(root && left && right && first && second && other);
    REQUIRE(root.Value()->TryAddChild(left.Value()));
    REQUIRE(root.Value()->TryAddChild(right.Value()));
    REQUIRE(left.Value()->TryAddChild(first.Value()));
    REQUIRE(left.Value()->TryAddChild(second.Value()));
    REQUIRE(right.Value()->TryAddChild(other.Value()));
    app.SetRoot(root.Value());
    REQUIRE(app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1));

    REQUIRE(app.SetFocus(3, *first.Value()));
    CHECK(root.Value()->entered == 1 && left.Value()->entered == 1 && right.Value()->entered == 0);
    CHECK(left.Value()->lastUser == 3 && app.IsFocusWithin(*left.Value()));
    CHECK(!app.IsFocusWithin(*right.Value()));

    // 같은 상자 안에서 옮기면 오지 않는다.
    REQUIRE(app.SetFocus(3, *second.Value()));
    CHECK(left.Value()->entered == 1 && left.Value()->left == 0);
    // 옮긴 것은 OnFocusMovedWithin이 알린다. 같은 요소에 다시 맞추면 오지 않는다.
    CHECK(left.Value()->moved == 2 && left.Value()->lastFocused == second.Value().Get());
    CHECK(root.Value()->moved == 2 && right.Value()->moved == 0);
    REQUIRE(app.SetFocus(3, *second.Value()));
    CHECK(left.Value()->moved == 2);

    // 옆 상자로 옮기면 공통 조상만 빠진다.
    REQUIRE(app.SetFocus(3, *other.Value()));
    CHECK(left.Value()->left == 1 && right.Value()->entered == 1);
    CHECK(root.Value()->entered == 1 && root.Value()->left == 0);
    CHECK(left.Value()->moved == 2 && right.Value()->moved == 1 && root.Value()->moved == 3);

    // 숨겨서 초점을 놓치면 나간 것으로 온다.
    right.Value()->SetVisibility(Visibility::Collapsed);
    app.BeginFrame();
    REQUIRE(app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1));
    CHECK(!app.GetFocus(3));
    CHECK(right.Value()->left == 1 && root.Value()->left == 1);

    REQUIRE(app.SetFocus(3, *first.Value()));
    app.ResetInput();
    CHECK(left.Value()->left == 2 && root.Value()->left == 2);

    // 초점을 쥔 요소를 떼면 다음 배치에서 남은 조상이 나감을 받는다.
    const auto frame = [&]() noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(LookViewport, {}), 1));
    };
    REQUIRE(app.SetFocus(3, *second.Value()));
    REQUIRE(left.Value()->RemoveChild(*second.Value()));
    REQUIRE(frame());
    CHECK(!app.GetFocus(3) && left.Value()->left == 3 && root.Value()->left == 3);

    // 요소가 이미 없어졌어도 같다.
    REQUIRE(left.Value()->TryAddChild(second.Value()));
    REQUIRE(frame());
    REQUIRE(app.SetFocus(3, *second.Value()));
    REQUIRE(left.Value()->RemoveChild(*second.Value()));
    second.Value().Reset();
    REQUIRE(frame());
    CHECK(!app.GetFocus(3) && left.Value()->left == 4 && root.Value()->left == 4);

    // 초점을 쥔 채 옆 상자로 옮기면 두 상자만 알림을 받는다.
    right.Value()->SetVisibility(Visibility::Visible);
    REQUIRE(frame());
    REQUIRE(app.SetFocus(3, *first.Value()));
    const uint32 rightEntered = right.Value()->entered;
    const uint32 rootEntered = root.Value()->entered;
    REQUIRE(left.Value()->RemoveChild(*first.Value()));
    REQUIRE(right.Value()->TryAddChild(first.Value()));
    REQUIRE(frame());
    CHECK(app.GetFocus(3).Get() == first.Value().Get());
    CHECK(left.Value()->left == 5 && right.Value()->entered == rightEntered + 1);
    CHECK(root.Value()->left == 4 && root.Value()->entered == rootEntered);
    app.ResetInput();
    REQUIRE(right.Value()->RemoveChild(*first.Value()));
    REQUIRE(left.Value()->TryAddChild(first.Value()));
    right.Value()->SetVisibility(Visibility::Collapsed);
    REQUIRE(frame());

    // 자식 올림도 부모에 온다(들어옴과 나감).
    REQUIRE(app.RoutePointer({PointerEventType::Move, {10, 10}}));
    CHECK(left.Value()->hovers == 1);
    app.ClearHover(0);
    CHECK(left.Value()->hovers == 2);
    app.SetRoot({});
}

} // namespace rocks::ui::row_look_tests
