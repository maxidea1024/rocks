#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphFit.h>
#include <GraphView/GraphGrid.h>
#include <GraphView/GraphViewTransform.h>
#include <TestSupport/Test.h>

// 그래프 화면 좌표 변환·확대 단계·전체 보기·격자 시험이다(Docs/Design/NodeGraph 11.4절 NG5a —
// UE SNodePanel ChangeZoomLevel·OnMouseWheel·GetNearestZoomLevel·ZoomToFit·PaintBackgroundAsLines와
// 같은 결과).

using namespace rocks;

namespace graph_view_transform_tests_file {

using editor::ComputeGraphGridLines;
using editor::FitGraphBox;
using editor::GraphDefaultZoomLevel;
using editor::GraphDetail;
using editor::GraphGridLine;
using editor::GraphGridLineKind;
using editor::GraphViewTransform;
using editor::GraphWheelSteps;
using editor::GraphZoomLevelCount;
using editor::GraphZoomLevels;

namespace {

constexpr float Tolerance = 1e-3f;

bool Near(float a, float b, float tolerance = Tolerance) noexcept {
    return math::Abs(a - b) <= tolerance;
}

bool Near(Vec2 a, Vec2 b, float tolerance = Tolerance) noexcept {
    return Near(a.x, b.x, tolerance) && Near(a.y, b.y, tolerance);
}

GraphViewTransform At(int32 level, Vec2 offset = {}) noexcept {
    GraphViewTransform view;
    view.zoomLevel = level;
    view.viewOffset = offset;
    return view;
}

const GraphGridLine* LineAt(Span<const GraphGridLine> lines, bool vertical,
                            float position) noexcept {
    for (const GraphGridLine& line : lines) {
        if (line.vertical == vertical && Near(line.position, position)) {
            return &line;
        }
    }

    return nullptr;
}

usize CountAxis(Span<const GraphGridLine> lines, bool vertical) noexcept {
    usize count = 0;
    for (const GraphGridLine& line : lines) {
        count += line.vertical == vertical ? 1 : 0;
    }

    return count;
}

} // namespace

// UE ChangeZoomLevel: 1:1 위로는 Ctrl로만 넘어가고, 이미 위면 자유롭다. 끝에서 멈추고 커서 아래
// 그래프 점은 제자리다.
TEST(GraphView_ZoomLevelRules) {
    const Vec2 cursor{120.0f, 80.0f};
    struct Case {
        int32 from;
        int32 delta;
        bool ctrl;
        int32 to;
    };
    const Case cases[] = {
        // 양성: 1:1 위는 Ctrl 없이 자유, 내릴 때 1:1에서 멈추지 않는다, 1:1에서 Ctrl로 오른다.
        {13, 1, false, 14},
        {14, -3, false, 11},
        {12, 1, true, 13},
        // 음성: 1:1에서 Ctrl 없이 오르지 않는다, 1:1 아래에서는 Ctrl이 있어도 한 번에 1:1을 넘지
        // 않는다.
        {12, 1, false, 12},
        {11, 3, true, 12},
        {10, 1, false, 11},
        // 끝 고정.
        {0, -1, false, 0},
        {19, 1, false, 19},
        {18, 5, true, 19},
        {3, -100, false, 0},
    };
    for (const Case& item : cases) {
        GraphViewTransform view = At(item.from, {37.0f, -12.0f});
        const Vec2 before = view.PanelToGraph(cursor);
        const bool changed = view.ZoomAbout(cursor, item.delta, item.ctrl);
        CHECK(view.zoomLevel == item.to);
        CHECK(changed == (item.to != item.from));
        CHECK(Near(view.PanelToGraph(cursor), before));
    }
}

// 휠 값은 0에서 먼 쪽으로 올림한 단계 수다(UE RoundFromZero — 0.2도 1단계).
TEST(GraphView_WheelSteps) {
    CHECK(GraphWheelSteps(0.0f) == 0);
    CHECK(GraphWheelSteps(0.2f) == 1);
    CHECK(GraphWheelSteps(-0.2f) == -1);
    CHECK(GraphWheelSteps(1.0f) == 1);
    CHECK(GraphWheelSteps(2.5f) == 3);
    CHECK(GraphWheelSteps(-2.5f) == -3);
    CHECK(GraphWheelSteps(1000.0f) == GraphZoomLevelCount);
}

// 배율 → 단계(UE GetNearestZoomLevel: 값 이상인 첫 단계, 모두보다 크면 기본 단계)와 상세 등급.
TEST(GraphView_ZoomAmountAndDetail) {
    GraphViewTransform view;
    CHECK(view.zoomLevel == GraphDefaultZoomLevel && view.Zoom() == 1.0f);
    view.SetZoomAmount(0.3f);
    CHECK(view.zoomLevel == 7 && view.Zoom() == 0.375f);
    view.SetZoomAmount(1.0f);
    CHECK(view.zoomLevel == GraphDefaultZoomLevel);
    view.SetZoomAmount(0.05f);
    CHECK(view.zoomLevel == 0);
    view.SetZoomAmount(5.0f);
    CHECK(view.zoomLevel == GraphDefaultZoomLevel);
    view.SetZoomAmount(1.6f);
    CHECK(view.zoomLevel == 16 && view.Detail() == GraphDetail::Full);

    CHECK(At(0).Detail() == GraphDetail::Lowest && At(4).Detail() == GraphDetail::Lowest);
    CHECK(At(5).Detail() == GraphDetail::Low && At(6).Detail() == GraphDetail::Low);
    CHECK(At(7).Detail() == GraphDetail::Medium && At(9).Detail() == GraphDetail::Medium);
    CHECK(At(10).Detail() == GraphDetail::Default && At(14).Detail() == GraphDetail::Default);
    CHECK(At(15).Detail() == GraphDetail::Full && At(19).Detail() == GraphDetail::Full);
    // 범위 밖 번호는 끝으로 자른다.
    CHECK(At(-4).Zoom() == GraphZoomLevels[0].amount && At(40).Zoom() == 2.0f);
}

// 그래프 ↔ 패널 왕복, 가운데 왕복, pan.
TEST(GraphView_TransformRoundTrip) {
    const Vec2 points[] = {{0, 0}, {123.5f, -77.25f}, {-4000, 2500}, {1e5f, -1e5f}};
    for (int32 level = 0; level < GraphZoomLevelCount; ++level) {
        const GraphViewTransform view = At(level, {-311.0f, 42.5f});
        for (const Vec2 point : points) {
            const Vec2 back = view.PanelToGraph(view.GraphToPanel(point));
            CHECK(Near(back, point, math::Max(Tolerance, math::Abs(point.x) * 1e-6f)));
        }
    }

    GraphViewTransform view = At(8);
    const Vec2 size{800, 600};
    view.SetCenter({250, -125}, size);
    CHECK(Near(view.Center(size), {250, -125}));
    CHECK(Near(view.GraphToPanel({250, -125}), {400, 300}));

    // pan: 그래프가 커서를 따라간다(패널 10 px = 그래프 20 단위 at 0.5).
    const Vec2 grabbed = view.PanelToGraph({100, 100});
    view.Pan({10, -6});
    CHECK(Near(view.GraphToPanel(grabbed), {110, 94}));
}

// UE ZoomToFit: 여백 25, 처음 들어가지 않는 단계의 앞 단계(1:1까지 검사), 모두 들어가면 1:1, 가운데
// 맞춤.
TEST(GraphView_FitGraphBox) {
    const Vec2 panel{800, 600};
    CHECK(!FitGraphBox({}, panel));
    const Box2<float> point[] = {{{100, 50}, {100, 50}}};
    CHECK(!FitGraphBox(point, {0, 600}));

    auto single = FitGraphBox(point, panel);
    REQUIRE(single);
    CHECK(single->zoomLevel == GraphDefaultZoomLevel);
    CHECK(Near(single->Center(panel), {100, 50}));

    const Box2<float> small[] = {{{0, 0}, {60, 40}}, {{20, 30}, {100, 100}}};
    auto fitted = FitGraphBox(small, panel);
    REQUIRE(fitted);
    CHECK(fitted->zoomLevel == GraphDefaultZoomLevel);
    CHECK(Near(fitted->Center(panel), {50, 50}));

    // 1000 + 50 = 1050 넓이: 0.75(단계 10)까지 들어가고 0.875(단계 11)는 넘친다.
    const Box2<float> medium[] = {{{0, 0}, {1000, 10}}};
    auto middle = FitGraphBox(medium, panel);
    REQUIRE(middle);
    CHECK(middle->zoomLevel == 10);
    CHECK(Near(middle->Center(panel), {500, 5}));

    // 800 + 50 = 850 넓이: 0.875(단계 11)는 들어가고 1:1은 넘친다 — UE는 1:1을 검사하지 않고
    // 12를 고르지만 Rocks는 11이다(잘리지 않는다).
    const Box2<float> wide[] = {{{0, 0}, {800, 10}}};
    auto almost = FitGraphBox(wide, panel);
    REQUIRE(almost);
    CHECK(almost->zoomLevel == GraphDefaultZoomLevel - 1);

    // 어디서도 안 들어가면 0이다.
    const Box2<float> huge[] = {{{-50000, 0}, {50000, 10}}};
    auto widest = FitGraphBox(huge, panel);
    REQUIRE(widest);
    CHECK(widest->zoomLevel == 0);
}

// 격자: 1:1 기본 칸 16, 0.5에서 두 배(경계 — 16 × 0.5 = 8), 작은 확대의 여러 번 두 배, 음수
// offset의 첫 규칙선 자리와 원점선(1 px 안).
TEST(GraphView_GridLines) {
    SystemAllocator allocator;
    Array<GraphGridLine> lines(allocator);

    REQUIRE(ComputeGraphGridLines(At(GraphDefaultZoomLevel), {100, 50}, lines));
    CHECK(CountAxis(lines.View(), false) == 4 && CountAxis(lines.View(), true) == 7);
    // 가로선이 먼저다(UE 순서).
    CHECK(!lines[0].vertical);
    const GraphGridLine* origin = LineAt(lines.View(), true, 0);
    REQUIRE(origin != nullptr);
    CHECK(origin->kind == GraphGridLineKind::Origin);
    const GraphGridLine* regular = LineAt(lines.View(), true, 16);
    REQUIRE(regular != nullptr);
    CHECK(regular->kind == GraphGridLineKind::Regular);

    // 0.5: 칸 8 px는 가장 작은 칸 이하라 두 배 — 16 px.
    REQUIRE(ComputeGraphGridLines(At(8), {100, 50}, lines));
    CHECK(LineAt(lines.View(), true, 16) != nullptr && LineAt(lines.View(), true, 8) == nullptr);
    // 0.675: 10.8 px 그대로.
    REQUIRE(ComputeGraphGridLines(At(9), {100, 50}, lines));
    CHECK(LineAt(lines.View(), true, 10.8f) != nullptr &&
          LineAt(lines.View(), true, 21.6f) != nullptr);
    // 0.1: 1.6 → 3.2 → 6.4 → 12.8 px.
    REQUIRE(ComputeGraphGridLines(At(0), {100, 50}, lines));
    CHECK(LineAt(lines.View(), true, 12.8f) != nullptr &&
          LineAt(lines.View(), true, 6.4f) == nullptr);

    // 음수 offset(-20): 주기 128, 첫 선 -108 → 4(일반), 20(원점 — 그래프 0), 148(규칙).
    REQUIRE(ComputeGraphGridLines(At(GraphDefaultZoomLevel, {-20, -20}), {200, 200}, lines));
    const GraphGridLine* first = LineAt(lines.View(), true, 4);
    const GraphGridLine* zero = LineAt(lines.View(), true, 20);
    const GraphGridLine* rule = LineAt(lines.View(), true, 148);
    REQUIRE(first != nullptr && zero != nullptr && rule != nullptr);
    CHECK(first->kind == GraphGridLineKind::Regular);
    CHECK(zero->kind == GraphGridLineKind::Origin);
    CHECK(rule->kind == GraphGridLineKind::Rule);
    CHECK(LineAt(lines.View(), false, 20) != nullptr &&
          LineAt(lines.View(), false, 20)->kind == GraphGridLineKind::Origin);

    // 소수 offset: 그래프 0의 선은 원점선이고 원점선은 축마다 하나다.
    REQUIRE(ComputeGraphGridLines(At(GraphDefaultZoomLevel, {-0.6f, 0}), {50, 50}, lines));
    const GraphGridLine* fractional = LineAt(lines.View(), true, 0.6f);
    REQUIRE(fractional != nullptr);
    CHECK(fractional->kind == GraphGridLineKind::Origin);
    usize origins = 0;
    for (const GraphGridLine& line : lines) {
        origins += line.vertical && line.kind == GraphGridLineKind::Origin ? 1 : 0;
    }

    CHECK(origins == 1);

    // 음성: 크기가 음수·유한하지 않음.
    auto negative = ComputeGraphGridLines(At(GraphDefaultZoomLevel), {-1, 10}, lines);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    const float nan = math::Sqrt(-1.0f);
    auto notFinite = ComputeGraphGridLines(At(GraphDefaultZoomLevel), {nan, 10}, lines);
    CHECK(!notFinite && notFinite.Error() == ErrorCode::InvalidArgument);
    auto empty = ComputeGraphGridLines(At(GraphDefaultZoomLevel), {0, 0}, lines);
    CHECK(empty && lines.IsEmpty());
}

} // namespace graph_view_transform_tests_file
