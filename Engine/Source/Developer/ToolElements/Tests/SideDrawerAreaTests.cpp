#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Drawers/SideDrawerArea.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Frame.h>

// 창 오른쪽의 옆 칸을 나누는 요소의 시험이다(Docs/Design/RocksStrata 20.13절 2): 칸이 없으면 내용이
// 전부다, 칸의 폭은 창 크기와 상관없다, 좁은 창에서는 최소 폭이 먼저다, 끌어 바꾼 폭을 놓을 때
// 알린다, 칸을 빼면 끌기가 끝나고 요소의 부모가 없어진다.
using namespace rocks;
using namespace rocks::ui;

namespace side_drawer_area_tests_file {

namespace {

constexpr Vec2 WideWindow{1400, 700};
constexpr Vec2 SmallWindow{700, 700};
constexpr Vec2 TinyWindow{300, 700};
constexpr float SideWidth = 480;
constexpr float SideMinWidth = 320;
constexpr float Tolerance = 0.01f;

struct SideBench {
    bool Make() noexcept {
        auto madeArea = SharedPtr<SideDrawerArea>::TryMake(allocator, allocator);
        auto madeContent = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto madeSide = SharedPtr<Frame>::TryMake(allocator, allocator);
        if (!madeArea || !madeContent || !madeSide) {
            return false;
        }

        area = madeArea.Value();
        content = madeContent.Value();
        side = madeSide.Value();
        area->SetOnWidthChanged(Delegate<void(float)>::CreateLambda([this](float width) noexcept {
            ++reports;
            reported = width;
        }));
        app.SetRoot(area);
        return area->SetContent(content) && Step(WideWindow);
    }

    bool Step(Vec2 size) noexcept {
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(size, {}), 1));
    }

    float ContentWidth() const noexcept {
        return content->GetGeometry().size.x;
    }

    float ShownWidth() const noexcept {
        return side->GetGeometry().size.x;
    }

    SystemAllocator allocator;
    Application app{allocator};
    SharedPtr<SideDrawerArea> area;
    SharedPtr<Frame> content;
    SharedPtr<Frame> side;
    uint32 reports = 0;
    float reported = 0;
};

bool Near(float left, float right) noexcept {
    return math::Abs(left - right) < Tolerance;
}

} // namespace

TEST(ToolElements_SideDrawerSplitsTheContent) {
    SideBench bench;
    REQUIRE(bench.Make());
    CHECK(Near(bench.ContentWidth(), WideWindow.x));

    bench.area->SetMinWidth(SideMinWidth);
    bench.area->SetWidth(SideWidth);
    REQUIRE(bench.area->SetSide(bench.side));
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ShownWidth(), SideWidth));
    CHECK(bench.ContentWidth() < WideWindow.x - SideWidth &&
          bench.ContentWidth() > WideWindow.x - SideWidth - 8);
    // 칸은 오른쪽 끝에 붙고 높이를 다 쓴다.
    const Geometry& shown = bench.side->GetGeometry();
    CHECK(Near(shown.render.Apply({}).x + SideWidth, WideWindow.x));
    CHECK(Near(shown.size.y, WideWindow.y));

    // 창이 좁아지면 내용에 남길 폭만큼 칸이 준다. 정한 폭은 그대로다.
    REQUIRE(bench.Step(SmallWindow));
    CHECK(Near(bench.ContentWidth(), SideDrawerArea::MinContentWidth));
    CHECK(bench.ShownWidth() < SideWidth && bench.ShownWidth() > SideMinWidth);
    CHECK(Near(bench.area->Width(), SideWidth));
    // 둘 다 지킬 수 없는 창에서도 칸이 창을 넘지 않는다.
    REQUIRE(bench.Step(TinyWindow));
    CHECK(bench.ShownWidth() <= TinyWindow.x && bench.ContentWidth() >= 0);
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ShownWidth(), SideWidth));

    // 끌지 않고 누르기만 하면 창 때문에 줄어든 폭이 정한 폭이 되지 않는다.
    REQUIRE(bench.Step(SmallWindow));
    const Vec2 edge{bench.side->GetGeometry().render.Apply({}).x - 1, 300};
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, edge}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, edge}));
    CHECK(Near(bench.area->Width(), SideWidth) && bench.reports == 0);

    // 칸을 빼면 내용이 다시 전부를 쓰고, 뺀 요소는 다른 곳에 넣을 수 있다.
    REQUIRE(bench.area->SetSide({}));
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ContentWidth(), WideWindow.x));
    CHECK(bench.side->Parent() == nullptr && !bench.area->Side());
}

// 창의 내용을 다시 만드는 쪽은 옛 내용을 먼저 빼고 새 것을 넣는다. 그동안 칸은 그대로다.
TEST(ToolElements_SideDrawerContentCanBeReplaced) {
    SideBench bench;
    REQUIRE(bench.Make());
    bench.area->SetWidth(SideWidth);
    REQUIRE(bench.area->SetSide(bench.side));
    REQUIRE(bench.Step(WideWindow));
    const float width = bench.ContentWidth();

    REQUIRE(bench.area->SetContent({}));
    CHECK(bench.content->Parent() == nullptr);
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ShownWidth(), SideWidth));

    auto next = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(next);
    REQUIRE(bench.area->SetContent(next.Value()));
    REQUIRE(bench.Step(WideWindow));
    CHECK(next.Value()->Parent() == bench.area.Get());
    CHECK(Near(next.Value()->GetGeometry().size.x, width));
    CHECK(Near(bench.ShownWidth(), SideWidth));
}

TEST(ToolElements_SideDrawerHeadStandsAboveTheSide) {
    constexpr float HeadHeight = 26;
    SideBench bench;
    REQUIRE(bench.Make());
    auto head = SharedPtr<Frame>::TryMake(bench.allocator, bench.allocator);
    REQUIRE(head);
    head.Value()->SetDesiredSize({0, HeadHeight});
    bench.area->SetWidth(SideWidth);
    REQUIRE(bench.area->SetSide(bench.side, head.Value()));
    REQUIRE(bench.Step(WideWindow));
    const Geometry& top = head.Value()->GetGeometry();
    CHECK(Near(top.size.x, SideWidth) && Near(top.size.y, HeadHeight));
    CHECK(Near(top.render.Apply({}).y, 0));
    CHECK(Near(bench.side->GetGeometry().render.Apply({}).y, HeadHeight));
    CHECK(Near(bench.side->GetGeometry().size.y, WideWindow.y - HeadHeight));
    CHECK(bench.area->Head() == head.Value());

    // 머리만 빼도 칸은 남는다.
    REQUIRE(bench.area->SetSide(bench.side));
    REQUIRE(bench.Step(WideWindow));
    CHECK(head.Value()->Parent() == nullptr && !bench.area->Head());
    CHECK(Near(bench.side->GetGeometry().size.y, WideWindow.y));

    REQUIRE(bench.area->SetSide(bench.side, head.Value()));
    REQUIRE(bench.area->SetSide({}));
    CHECK(head.Value()->Parent() == nullptr && bench.side->Parent() == nullptr);
}

TEST(ToolElements_SideDrawerWidthFollowsTheDrag) {
    SideBench bench;
    REQUIRE(bench.Make());
    bench.area->SetMinWidth(SideMinWidth);
    bench.area->SetWidth(SideWidth);
    REQUIRE(bench.area->SetSide(bench.side));
    REQUIRE(bench.Step(WideWindow));

    const float edge = bench.side->GetGeometry().render.Apply({}).x - 1;
    const Vec2 grab{edge, 300};
    CHECK(bench.area->QueryMouseCursor(grab) == input::MouseCursor::ResizeHorizontal);
    CHECK(bench.area->QueryMouseCursor({100, 300}) != input::MouseCursor::ResizeHorizontal);

    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, grab}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {grab.x - 100, grab.y}}));
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ShownWidth(), SideWidth + 100));
    // 끄는 동안에는 알리지 않는다.
    CHECK(bench.reports == 0);
    // 최소 폭보다 좁혀지지 않는다.
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {grab.x + 400, grab.y}}));
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ShownWidth(), SideMinWidth));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {grab.x + 400, grab.y}}));
    CHECK(bench.reports == 1 && Near(bench.reported, SideMinWidth));
    // 놓은 뒤의 이동은 폭을 바꾸지 않는다.
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {grab.x - 200, grab.y}}));
    CHECK(Near(bench.area->Width(), SideMinWidth) && bench.reports == 1);

    // 내용에 남길 폭을 넘겨 넓히면 보이던 폭이 정한 폭이다.
    REQUIRE(bench.Step(WideWindow));
    const Vec2 again{bench.side->GetGeometry().render.Apply({}).x - 1, 300};
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, again}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {-500, again.y}}));
    REQUIRE(bench.Step(WideWindow));
    CHECK(Near(bench.ContentWidth(), SideDrawerArea::MinContentWidth));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {-500, again.y}}));
    CHECK(bench.reports == 2 && Near(bench.reported, bench.ShownWidth()));
}

} // namespace side_drawer_area_tests_file
