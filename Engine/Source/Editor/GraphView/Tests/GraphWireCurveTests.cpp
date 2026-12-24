#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphView/GraphSliceLine.h>
#include <GraphView/GraphWireCurve.h>
#include <TestSupport/Test.h>

// 연결선 곡선 시험이다(Docs/Design/NodeGraph 11.4절 NG5b2 WirePainter·NG5b4 GD-V36): 접선 식(앞·
// 뒤·자르기·방향 인자), 분할 평탄도·끝점 일치, bbox, hover(위·가까움·먼 점·bbox 밖·가까운 끝),
// 꺾은선(네 점·방향·배율, 상자, 둥근 꺾임 점·반경 줄임, hover, 길이 비율 점).

using namespace rocks;

namespace graph_wire_curve_tests_file {

using editor::ComputeWireBounds;
using editor::ComputeWireCurve;
using editor::ComputeWireLine;
using editor::ComputeWirePath;
using editor::ComputeWireTangent;
using editor::EvaluateWireCurve;
using editor::FlattenWireCurve;
using editor::GraphWireCurve;
using editor::GraphWireForm;
using editor::GraphWireHover;
using editor::GraphWireShape;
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

// 꺾은선 네 점: 출력 시작은 +x, 입력 끝은 −x로 꺾이고(뒤로 가는 선도 핀 바깥쪽), 입력에서 시작하는
// 미리보기 선은 반대다. ComputeWirePath는 꺾임 길이·반경에 배율을 곱하고 Curve면 곡선 그대로다.
TEST(GraphView_WireLinePoints) {
    const GraphWireCurve line = ComputeWireLine({0, 0}, {200, 80}, 16, 6);
    CHECK(line.shape == GraphWireShape::Line);
    CHECK(Near(line.points[0], {0, 0}));
    CHECK(Near(line.points[1], {16, 0}));
    CHECK(Near(line.points[2], {184, 80}));
    CHECK(Near(line.points[3], {200, 80}));
    CHECK(math::Abs(line.cornerRadius - 6.0f) <= Tolerance);

    const GraphWireCurve backward = ComputeWireLine({300, 0}, {0, 100}, 16, 6);
    CHECK(Near(backward.points[1], {316, 0}));
    CHECK(Near(backward.points[2], {-16, 100}));

    const GraphWireCurve preview =
        ComputeWireLine({0, 0}, {200, 80}, 16, 6, PinDirection::Input, PinDirection::Output);
    CHECK(Near(preview.points[1], {-16, 0}));
    CHECK(Near(preview.points[2], {216, 80}));

    // 음수 길이·반경은 0이다.
    const GraphWireCurve flat = ComputeWireLine({0, 0}, {50, 0}, -3, -1);
    CHECK(Near(flat.points[1], {0, 0}));
    CHECK(flat.cornerRadius == 0.0f);

    const GraphWireCurve scaled =
        ComputeWirePath({0, 0}, {200, 80}, GraphWireForm{GraphWireShape::Line, 2.0f});
    CHECK(Near(scaled.points[1], {editor::GraphWireLineStub * 2.0f, 0}));
    CHECK(math::Abs(scaled.cornerRadius - editor::GraphWireLineCornerRadius * 2.0f) <= Tolerance);
    const GraphWireCurve curve = ComputeWirePath({0, 0}, {300, 50}, GraphWireForm{});
    const GraphWireCurve expected = ComputeWireCurve({0, 0}, {300, 50});
    CHECK(curve.shape == GraphWireShape::Curve);
    for (usize index = 0; index < 4; ++index) {
        CHECK(Near(curve.points[index], expected.points[index]));
    }

    // 길이 비율 점: 0은 시작, 1은 끝, 가운데는 꺾은선 길이의 절반 자리다.
    CHECK(Near(EvaluateWireCurve(line, 0.0f), {0, 0}));
    CHECK(Near(EvaluateWireCurve(line, 1.0f), {200, 80}));
    const GraphWireCurve straight = ComputeWireLine({0, 0}, {100, 0}, 10, 0);
    CHECK(Near(EvaluateWireCurve(straight, 0.5f), {50, 0}));
}

// 꺾은선 상자는 네 점 상자다(뒤로 가는 선은 꺾임이 끝점 밖으로 나간다). 나눈 점은 시작·끝이 같고
// 꺾임마다 둥근 꺾임 점(선분 수 + 1)이며 모두 상자 안이다. 둥근 꺾임 가운데는 꺾임 점을 제어점으로
// 둔 2차 Bezier 가운데다. 짧은 가운데 선분은 반경을 그 절반으로 줄인다. 비유한 반경은 거부한다.
TEST(GraphView_WireLineFlatten) {
    SystemAllocator allocator;
    Array<Vec2> points(allocator);
    const GraphWireCurve backward = ComputeWireLine({300, 0}, {0, 100}, 16, 6);
    const Box2<float> bounds = ComputeWireBounds(backward);
    CHECK(Near(bounds.min, {-16, 0}));
    CHECK(Near(bounds.max, {316, 100}));
    REQUIRE(FlattenWireCurve(backward, points));
    CHECK(points.Size() == editor::GraphWireLineMaxPoints);
    CHECK(Near(points[0], {300, 0}));
    CHECK(Near(points.Last(), {0, 100}));
    for (const Vec2& point : points) {
        CHECK(point.x >= bounds.min.x - Tolerance && point.x <= bounds.max.x + Tolerance);
        CHECK(point.y >= bounds.min.y - Tolerance && point.y <= bounds.max.y + Tolerance);
    }

    const GraphWireCurve line = ComputeWireLine({0, 0}, {200, 80}, 16, 6);
    REQUIRE(FlattenWireCurve(line, points));
    REQUIRE(points.Size() == editor::GraphWireLineMaxPoints);
    // 첫 꺾임: (10, 0)에서 (16, 0)을 지나 가운데 선분 방향으로 6 나간 점까지다.
    const Vec2 corner{16, 0};
    const Vec2 along = Vec2{184, 80} - corner;
    const float length = math::Sqrt(along.x * along.x + along.y * along.y);
    const Vec2 from{10, 0};
    const Vec2 to = corner + along * (6.0f / length);
    const int32 half = editor::GraphWireLineCornerSegments / 2;
    CHECK(Near(points[1], from));
    CHECK(Near(points[1 + editor::GraphWireLineCornerSegments], to));
    const float s = static_cast<float>(half) / editor::GraphWireLineCornerSegments;
    const float u = 1.0f - s;
    CHECK(Near(points[1 + half], from * (u * u) + corner * (2.0f * u * s) + to * (s * s)));

    // 가운데 선분 8: 반경은 4로 준다.
    REQUIRE(FlattenWireCurve(ComputeWireLine({0, 0}, {40, 0}, 16, 6), points));
    CHECK(Near(points[1], {12, 0}));

    // 반경 0이면 꺾임 점 자체다(네 점).
    REQUIRE(FlattenWireCurve(ComputeWireLine({0, 0}, {200, 80}, 16, 0), points));
    CHECK(points.Size() == 4);
    CHECK(Near(points[1], {16, 0}));

    GraphWireCurve broken = line;
    broken.cornerRadius = math::Sqrt(-1.0f);
    auto rejected = FlattenWireCurve(broken, points);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

// 꺾은선 hover: 가운데 선분·꺾임 선 위는 hover, 꺾임 바깥 모서리(둥글게 깎인 자리)는 가까움만, 먼
// 점은 아니다. 가까운 끝은 두 끝 거리 비교다.
TEST(GraphView_WireLineHover) {
    const GraphWireCurve line = ComputeWireLine({0, 0}, {200, 80}, 16, 6);
    const GraphWireHover middle = TestWireHover(line, {100, 40}, DataThickness);
    CHECK(middle.hover && middle.closeToSpline);
    const GraphWireHover stub = TestWireHover(line, {5, 0}, DataThickness);
    CHECK(stub.hover);
    CHECK(stub.startDistanceSquared < stub.endDistanceSquared);
    const GraphWireHover endStub = TestWireHover(line, {195, 80}, DataThickness);
    CHECK(endStub.hover && endStub.endDistanceSquared < endStub.startDistanceSquared);
    const GraphWireHover corner = TestWireHover(line, {16, -3}, DataThickness);
    CHECK(!corner.hover && corner.closeToSpline);
    const GraphWireHover away = TestWireHover(line, {100, 80}, DataThickness);
    CHECK(!away.hover && !away.closeToSpline);
}

// 자르기 선: 곡선과 꺾은선을 가로지르면 만난다. 상자 안이어도 선에 닿지 않으면 아니다. 끝이 닿거나
// 선을 따라 겹치면 만난 것이고, 길이 0은 아니다. 비유한 곡선은 오류다.
TEST(GraphView_WireSliceCrosses) {
    SystemAllocator allocator;
    Array<Vec2> points(allocator);
    const auto crosses = [&](Vec2 from, Vec2 to, const GraphWireCurve& curve) noexcept {
        auto crossed = editor::SliceCrossesWire({from, to}, curve, points);
        return crossed && crossed.Value();
    };
    const GraphWireCurve curve = ComputeWireCurve({0, 0}, {200, 100});
    const Vec2 middle = EvaluateWireCurve(curve, 0.5f);
    CHECK(crosses(middle - Vec2{0, 30}, middle + Vec2{0, 30}, curve));
    CHECK(crosses(middle + Vec2{0, 30}, middle - Vec2{0, 30}, curve));
    CHECK(!crosses({5, 60}, {40, 95}, curve));
    CHECK(!crosses({-50, -50}, {-10, 200}, curve));
    CHECK(!crosses(middle, middle, curve));

    const GraphWireCurve line = ComputeWireLine({0, 0}, {200, 80}, 16, 6);
    CHECK(crosses({100, 0}, {100, 80}, line));
    CHECK(crosses({100, 0}, {100, 40}, line));
    CHECK(!crosses({100, 0}, {100, 30}, line));
    const GraphWireCurve flat = ComputeWireLine({0, 0}, {200, 0}, 16, 6);
    CHECK(crosses({50, 0}, {80, 0}, flat));
    CHECK(!crosses({210, 0}, {260, 0}, flat));

    GraphWireCurve broken = line;
    broken.cornerRadius = math::Sqrt(-1.0f);
    CHECK(!editor::SliceCrossesWire({{100, 0}, {100, 80}}, broken, points));
}

} // namespace graph_wire_curve_tests_file
