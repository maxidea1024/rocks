#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphWireCurve.h>
#include <TestSupport/Test.h>

// 연결선 곡선 시험이다(Docs/Design/NodeGraph 11.4절 NG5b2 WirePainter): 접선 식(앞·뒤·자르기·방향
// 인자), 분할 평탄도·끝점 일치, bbox, hover(위·가까움·먼 점·bbox 밖·가까운 끝).

using namespace rocks;

namespace graph_wire_curve_tests_file {

using editor::ComputeWireBounds;
using editor::ComputeWireCurve;
using editor::ComputeWireTangent;
using editor::EvaluateWireCurve;
using editor::FlattenWireCurve;
using editor::GraphWireCurve;
using editor::GraphWireHover;
using editor::TestWireHover;
using nodegraph::PinDirection;

namespace {

constexpr float Tolerance = 1e-3f;
constexpr float DataThickness = 1.5f;
// 곡선 표본 수다(분할 결과와 곡선 사이 거리 검사).
constexpr int32 CurveSamples = 64;

bool Near(Vec2 a, Vec2 b, float tolerance = Tolerance) noexcept {
    return math::Abs(a.x - b.x) <= tolerance && math::Abs(a.y - b.y) <= tolerance;
}

float SegmentDistance(Vec2 point, Vec2 from, Vec2 to) noexcept {
    const Vec2 along = to - from;
    const float length = along.x * along.x + along.y * along.y;
    float t = 0.0f;
    if (length > 0.0f) {
        const Vec2 offset = point - from;
        t = math::Clamp((offset.x * along.x + offset.y * along.y) / length, 0.0f, 1.0f);
    }

    const Vec2 gap = point - (from + along * t);
    return math::Sqrt(gap.x * gap.x + gap.y * gap.y);
}

// 곡선 표본마다 꺾은선까지 거리의 최댓값이다.
float MaxDeviation(const GraphWireCurve& curve, const Array<Vec2>& points) noexcept {
    float worst = 0.0f;
    for (int32 sample = 0; sample <= CurveSamples; ++sample) {
        const Vec2 point = EvaluateWireCurve(curve, static_cast<float>(sample) / CurveSamples);
        float best = 3.0e38f;
        for (usize index = 1; index < points.Size(); ++index) {
            best = math::Min(best, SegmentDistance(point, points[index - 1], points[index]));
        }

        worst = math::Max(worst, best);
    }

    return worst;
}

} // namespace

// 접선: 앞으로는 가로·세로 차 합(1000까지), 뒤로는 200까지 자른 뒤 (2, 0)·(1.5, 0) 배율 합이다.
TEST(GraphView_WireTangent) {
    CHECK(Near(ComputeWireTangent({0, 0}, {300, 50}), {350, 0}));
    CHECK(Near(ComputeWireTangent({0, 0}, {2000, -1500}), {2000, 0}));
    CHECK(Near(ComputeWireTangent({300, 0}, {0, 100}), {550, 0}));
    CHECK(Near(ComputeWireTangent({300, 0}, {0, 1000}), {700, 0}));

    // 기본 방향(출력 → 입력)은 P0 + T/3, P3 − T/3이다.
    const GraphWireCurve curve = ComputeWireCurve({0, 0}, {300, 50});
    CHECK(Near(curve.points[1], {350.0f / 3.0f, 0}));
    CHECK(Near(curve.points[2], {300 - 350.0f / 3.0f, 50}));
    // 입력에서 시작하면(미리보기 선) 시작 접선이 반대다.
    const GraphWireCurve reversed =
        ComputeWireCurve({0, 0}, {300, 50}, PinDirection::Input, PinDirection::Output);
    CHECK(Near(reversed.points[1], {-350.0f / 3.0f, 0}));
    CHECK(Near(reversed.points[2], {300 + 350.0f / 3.0f, 50}));
}

// 분할: 첫 점·끝 점이 곡선 끝과 같고 곡선은 꺾은선에서 허용 거리 근처 안이다. 직선은 두 점이다.
// 비유한 제어점은 거부한다.
TEST(GraphView_WireFlatten) {
    SystemAllocator allocator;
    Array<Vec2> points(allocator);
    const GraphWireCurve curve = ComputeWireCurve({10, 20}, {-200, 300});
    REQUIRE(FlattenWireCurve(curve, points));
    REQUIRE(points.Size() > 2);
    CHECK(Near(points[0], {10, 20}));
    CHECK(Near(points.Last(), {-200, 300}));
    CHECK(MaxDeviation(curve, points) <= editor::WireFlatnessTolerance * 2.0f);
    CHECK(points.Size() <= (usize(1) << editor::MaxWireSubdivisionDepth) + 1);

    REQUIRE(FlattenWireCurve(ComputeWireCurve({0, 0}, {100, 0}), points));
    CHECK(points.Size() == 2);

    GraphWireCurve broken = curve;
    broken.points[2].x = math::Sqrt(-1.0f);
    auto rejected = FlattenWireCurve(broken, points);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

// bbox는 두 끝점과 접선 4/27 기여점을 담는다(뒤로 가는 선은 끝점 밖으로 나간다).
TEST(GraphView_WireBounds) {
    const GraphWireCurve backward = ComputeWireCurve({300, 0}, {0, 100});
    const Box2<float> bounds = ComputeWireBounds(backward);
    // 접선 (550, 0)의 4/27이 시작점 오른쪽·끝점 왼쪽으로 민다.
    CHECK(Near(bounds.min, {-550.0f * 4.0f / 27.0f, 0}));
    CHECK(Near(bounds.max, {300 + 550.0f * 4.0f / 27.0f, 100}));
    for (int32 sample = 0; sample <= CurveSamples; ++sample) {
        const Vec2 point = EvaluateWireCurve(backward, static_cast<float>(sample) / CurveSamples);
        CHECK(point.x >= bounds.min.x - Tolerance && point.x <= bounds.max.x + Tolerance);
    }
}

// hover: 곡선 위는 hover, 허용 거리(2 + 두께/2) 밖이고 close 6 안은 closeToSpline만, 더 먼 점과
// bbox 밖은 둘 다 아니다. 가까운 끝은 두 끝 거리 비교다.
TEST(GraphView_WireHover) {
    const GraphWireCurve curve = ComputeWireCurve({0, 0}, {200, 100});
    const Vec2 middle = EvaluateWireCurve(curve, 0.5f);
    const GraphWireHover on = TestWireHover(curve, middle, DataThickness);
    CHECK(on.hover && on.closeToSpline);
    CHECK(on.distanceSquared < 0.5f);

    // 가운데에서 곡선은 거의 대각선이라 세로로 6 떨어진 점은 곡선에서 약 6 × cos 안쪽이다.
    const GraphWireHover nearby = TestWireHover(curve, middle + Vec2{0, 6}, DataThickness);
    CHECK(!nearby.hover && nearby.closeToSpline);
    const GraphWireHover away = TestWireHover(curve, middle + Vec2{0, 30}, DataThickness);
    CHECK(!away.hover && !away.closeToSpline);
    const GraphWireHover outside = TestWireHover(curve, {1000, 1000}, DataThickness);
    CHECK(!outside.hover && !outside.closeToSpline);
    CHECK(outside.distanceSquared > 1.0e30f);

    // 두께가 두꺼우면 허용 거리가 넓다.
    const GraphWireHover thick = TestWireHover(curve, middle + Vec2{0, 6}, 12.0f);
    CHECK(thick.hover);

    const GraphWireHover start = TestWireHover(curve, {1, 1}, DataThickness);
    CHECK(start.hover && start.startDistanceSquared < start.endDistanceSquared);
    const GraphWireHover end = TestWireHover(curve, {199, 100}, DataThickness);
    CHECK(end.hover && end.endDistanceSquared < end.startDistanceSquared);
}

} // namespace graph_wire_curve_tests_file
