#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/ListView.h>

// 목록의 맨 아래 따라가기와 보던 자리 시험이다(Docs/Design/UiToolkit 38.7절).

namespace rocks::ui {

namespace list_view_follow_tests_file {

constexpr float ViewHeight = 100;

class TallRow final : public Element {
    ROCKS_UI_ELEMENT(TallRow, Element)

public:
    explicit TallRow(Allocator& allocator) noexcept : Element(allocator) {
    }

    Vec2 ComputeDesiredSize(float) const noexcept override {
        return {100, height};
    }

    float height = 0;
};

class TallSource final : public TableRowSource {
public:
    uint32 RootCount() const noexcept override {
        return count;
    }

    uint64 RootKey(uint32 index) const noexcept override {
        return skipped + index + 1;
    }

    Result<SharedPtr<Element>> CreateRow(Allocator& allocator) noexcept override {
        auto row = SharedPtr<TallRow>::TryMake(allocator, allocator);
        return row ? Result<SharedPtr<Element>>::Success(Move(row.Value()))
                   : Result<SharedPtr<Element>>::Failure(row.Error());
    }

    Result<void> BindRow(Element& row, TableItem item) noexcept override {
        auto& tall = StaticElementCast<TallRow>(row);
        tall.height = HeightOf(item.key);
        tall.InvalidateLayout();
        return Result<void>::Success();
    }

    // 23에서 80까지 섞인 높이다.
    float HeightOf(uint64 key) const noexcept {
        return key == changed ? changedHeight : 23.0f + static_cast<float>(key * 7 % 4) * 19.0f;
    }

    uint32 count = 0;
    uint64 skipped = 0;
    uint64 changed = 0;
    float changedHeight = 0;
};

struct Bench {
    explicit Bench(uint32 count) noexcept {
        source.count = count;
        auto made = SharedPtr<ListView>::TryMake(allocator, allocator, source);
        REQUIRE(made);
        view = made.Value();
        REQUIRE(view->SetRowHeight(1));
        REQUIRE(view->SetEstimatedRowHeight(50.0f));
        view->SetRowHeightMode(ListRowHeightMode::Measured);
        view->SetShowScrollbar(false);
        view->SetOnFollowingEndChanged(Delegate<void(bool)>::CreateLambda(
            [this](bool following) noexcept { told = following ? 1 : 0; }));
        view->SetFollowsEnd(true);
        app.SetRoot(view);
    }

    ~Bench() noexcept {
        app.SetRoot({});
    }

    void Draw(float height = ViewHeight) noexcept {
        REQUIRE(app.UpdatePaintCache(Geometry::Root({100, height}, {}), 1));
    }

    void Append(uint32 more) noexcept {
        source.count += more;
        view->RefreshItems();
        Draw();
    }

    // 붙은 행의 위 끝이다(화면 밖이면 비어 있다).
    Optional<float> TopOf(uint64 key) const noexcept {
        for (usize row = 0; row < view->RowCount(); ++row) {
            if (view->ItemAtRow(row).key == key) {
                return view->ChildAt(row)->GetGeometry().WindowBounds().Value().min.y;
            }
        }

        return {};
    }

    // 마지막 항목의 아래 끝이 화면의 아래 끝에 닿는지다.
    bool EndsAtTheBottom(float height = ViewHeight) const noexcept {
        const uint64 last = source.skipped + source.count;
        const Optional<float> top = TopOf(last);
        return top && *top + source.HeightOf(last) == height;
    }

    // 붙은 행 하나의 높이를 바꾼다.
    void Resize(uint64 key, float height) noexcept {
        source.changed = key;
        source.changedHeight = height;
        for (usize row = 0; row < view->RowCount(); ++row) {
            if (view->ItemAtRow(row).key == key) {
                StaticElementCast<TallRow>(*view->ChildAt(row)).height = height;
                view->ChildAt(row)->InvalidateLayout();
            }
        }
    }

    SystemAllocator allocator;
    TallSource source;
    Application app{allocator};
    SharedPtr<ListView> view;
    // 마지막으로 들은 것이다(-1이면 아직 없다).
    int32 told = -1;
};

TEST(UiFramework_ListFollowsTheEnd) {
    Bench bench(0);
    bench.Draw();
    CHECK(bench.view->IsFollowingEnd());
    bench.Append(40);
    CHECK(bench.EndsAtTheBottom());
    // 새 항목, 커진 행, 줄어든 행, 낮아진 화면에서 모두 맨 아래다.
    bench.Append(1);
    CHECK(bench.EndsAtTheBottom());
    bench.Resize(41, 260);
    bench.Draw();
    CHECK(bench.EndsAtTheBottom());
    bench.Resize(41, 12);
    bench.Draw();
    CHECK(bench.EndsAtTheBottom());
    bench.Draw(60);
    CHECK(bench.EndsAtTheBottom(60));
    CHECK(bench.told == -1);
}

TEST(UiFramework_ListStopsFollowingWhenScrolledUp) {
    Bench bench(40);
    REQUIRE(bench.view->ScrollToEnd());
    bench.Draw();
    REQUIRE(bench.EndsAtTheBottom());
    // 조금만 올려도 멈춘다.
    REQUIRE(bench.view->SetScrollOffset(bench.view->ScrollOffset() - 2));
    bench.Draw();
    CHECK(!bench.view->IsFollowingEnd());
    CHECK(bench.told == 0);
    // 길이가 그대로인 배치가 이어져도 다시 붙지 않는다.
    bench.Append(0);
    bench.Append(0);
    CHECK(!bench.view->IsFollowingEnd());
    const uint64 top = bench.view->ItemAtRow(0).key;
    const float before = *bench.TopOf(top);
    bench.Append(5);
    CHECK(*bench.TopOf(top) == before);

    // 맨 아래로 돌아오면 다시 따라간다.
    REQUIRE(bench.view->SetScrollOffset(1e9));
    bench.Draw();
    CHECK(bench.view->IsFollowingEnd());
    CHECK(bench.told == 1);
    bench.Append(5);
    CHECK(bench.EndsAtTheBottom());

    // 위에서 ScrollToEnd를 부르면 한 배치에 닿는다.
    REQUIRE(bench.view->SetScrollOffset(0));
    bench.Draw();
    CHECK(bench.told == 0);
    REQUIRE(bench.view->ScrollToEnd());
    CHECK(bench.view->IsFollowingEnd());
    bench.Draw();
    CHECK(bench.EndsAtTheBottom());
    // 항목으로 가는 스크롤은 따라가지 않는다.
    REQUIRE(bench.view->ScrollIndexIntoView(3, ScrollIntoViewAlignment::Start));
    bench.Draw();
    CHECK(!bench.view->IsFollowingEnd());
    CHECK(*bench.TopOf(4) == 0.0f);
}

// 끝의 행을 펼쳐도 누른 자리는 그대로다. 접어서 다시 맨 아래면 이어서 따라간다.
TEST(UiFramework_ListHoldPlaceKeepsAnExpandedRowStill) {
    Bench bench(40);
    REQUIRE(bench.view->ScrollToEnd());
    bench.Draw();
    const float before = *bench.TopOf(40);
    const float small = bench.source.HeightOf(40);
    bench.view->HoldPlace();
    bench.Resize(40, small + 200);
    bench.Draw();
    CHECK(*bench.TopOf(40) == before);
    CHECK(!bench.view->IsFollowingEnd());
    bench.view->HoldPlace();
    bench.Resize(40, small);
    bench.Draw();
    CHECK(*bench.TopOf(40) == before);
    CHECK(bench.view->IsFollowingEnd());
}

TEST(UiFramework_ListPlaceSurvivesANewView) {
    ListPlace place;
    uint64 key = 0;
    float top = 0;
    {
        Bench bench(200);
        bench.Draw();
        REQUIRE(bench.view->ScrollIndexIntoView(120, ScrollIntoViewAlignment::Start));
        bench.Draw();
        REQUIRE(bench.view->SetScrollOffset(bench.view->ScrollOffset() + 11));
        bench.Draw();
        place = bench.view->GetPlace();
        key = bench.view->ItemAtRow(0).key;
        top = *bench.TopOf(key);
        CHECK(place.key == Optional<uint64>(key));
    }

    // 앞의 행을 재지 않은 새 목록이다.
    Bench bench(200);
    bench.view->SetPlace(place);
    bench.Draw();
    CHECK(bench.view->ItemAtRow(0).key == key);
    CHECK(*bench.TopOf(key) == top);
    CHECK(!bench.view->IsFollowingEnd());

    // 항목이 없으면 지금 자리다. 빈 자리는 맨 위다.
    bench.view->SetPlace({.key = 9999, .offset = 5});
    bench.Draw();
    CHECK(bench.view->RowCount() > 0);
    bench.view->SetPlace({});
    bench.Draw();
    CHECK(bench.view->ScrollOffset() == 0.0);
    CHECK(bench.view->ItemAtRow(0).key == 1);
}

// 재지 않은 행이 위에서 나와도 보던 행은 휠로 옮긴 만큼만 움직인다.
TEST(UiFramework_ListScrollsUpOverUnmeasuredRowsWithoutJumps) {
    Bench bench(400);
    REQUIRE(bench.view->SetWheelStep(30.0f));
    REQUIRE(bench.view->ScrollToEnd());
    bench.Draw();
    for (uint32 step = 0; step < 60; ++step) {
        const uint64 key = bench.view->ItemAtRow(0).key;
        const float before = *bench.TopOf(key);
        PointerEvent wheel{PointerEventType::Wheel, {50, 50}, 0};
        wheel.wheel = 1;
        REQUIRE(bench.app.RoutePointer(wheel));
        bench.Draw();
        CHECK(*bench.TopOf(key) == before + 30.0f);
    }

    CHECK(bench.view->SetWheelStep(0.0f).Error() == ErrorCode::InvalidArgument);
    CHECK(bench.view->SetEstimatedRowHeight(-1.0f).Error() == ErrorCode::InvalidArgument);
}

// 한 화면 안에서 맨 위로 갈 때 위의 행이 추정보다 높아도 첫 행에 닿는다. 휠은 옮긴 만큼만 간다.
TEST(UiFramework_ListReachesTheTopOverTallRows) {
    for (const bool wheels : {false, true}) {
        Bench bench(40);
        bench.source.changed = 1;
        bench.source.changedHeight = 900;
        bench.view->SetFollowsEnd(false);
        REQUIRE(bench.view->ScrollIndexIntoView(1, ScrollIntoViewAlignment::Start));
        bench.Draw();
        REQUIRE(bench.view->SetWheelStep(1000.0f));
        REQUIRE(bench.view->ItemAtRow(0).key == 2);
        const double before = bench.view->ScrollOffset();
        REQUIRE(before > 0 && before < ViewHeight);
        if (wheels) {
            PointerEvent wheel{PointerEventType::Wheel, {50, 50}, 0};
            wheel.wheel = 1;
            REQUIRE(bench.app.RoutePointer(wheel));
            bench.Draw();
            CHECK(*bench.TopOf(2) == static_cast<float>(before));
        } else {
            REQUIRE(bench.view->SetScrollOffset(0));
            bench.Draw();
            CHECK(bench.view->ScrollOffset() == 0.0 && *bench.TopOf(1) == 0.0f);
        }
    }
}

// 만든 행은 보이는 수에 비례한다. 최소 높이가 1이어도 추정 높이가 첫 배치를 막는다.
TEST(UiFramework_ListFollowBuildsOnlyVisibleRows) {
    Bench bench(5000);
    REQUIRE(bench.view->ScrollToEnd());
    bench.Draw();
    CHECK(bench.EndsAtTheBottom());
    CHECK(bench.view->Stats().rowsCreated <= 12);
    for (uint32 i = 0; i < 200; ++i) {
        bench.Append(1);
        CHECK(bench.EndsAtTheBottom());
    }

    CHECK(bench.view->Stats().rowsCreated <= 12);
}

} // namespace list_view_follow_tests_file

} // namespace rocks::ui
