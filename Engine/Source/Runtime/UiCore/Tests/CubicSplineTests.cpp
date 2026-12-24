#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>

// 3차 Bezier 곡선을 선분으로 나누고 그리는 시험이다(Docs/Design/UiToolkit 53.12.3절).

namespace rocks::ui {

namespace cubic_spline_tests_file {

constexpr float SplineTestTolerance = 0.25f;

// 곡선 위 점에서 꺾은선까지 가장 먼 거리다.
float SplineDeviation(const CubicSpline& spline, Span<const Vec2> points) noexcept {
    constexpr int32 Samples = 500;
    float worst = 0;
    for (int32 step = 0; step <= Samples; ++step) {
        const Vec2 at = spline.Evaluate(static_cast<float>(step) / Samples);
        float nearest = 1.0e9f;
        for (usize index = 1; index < points.Size(); ++index) {
            const Vec2 along = points[index] - points[index - 1];
            const float length = Dot(along, along);
            const float t =
                length > 0 ? math::Clamp(Dot(at - points[index - 1], along) / length, 0.0f, 1.0f)
                           : 0.0f;
            const Vec2 offset = at - (points[index - 1] + along * t);
            nearest = math::Min(nearest, math::Sqrt(Dot(offset, offset)));
        }

        worst = math::Max(worst, nearest);
    }

    return worst;
}

TEST(UiCore_CubicSplineFlattensWithinTolerance) {
    SystemAllocator allocator;
    Array<Vec2> points(allocator);
    const CubicSpline curved{{{0, 0}, {200, 0}, {-100, 300}, {100, 300}}};
    REQUIRE(FlattenCubicSpline(curved, SplineTestTolerance, points));
    CHECK(points[0] == curved.points[0]);
    CHECK(points[points.Size() - 1] == curved.points[3]);
    CHECK(SplineDeviation(curved, points.View()) <= SplineTestTolerance);
    const usize fine = points.Size();
    REQUIRE(FlattenCubicSpline(curved, 8.0f, points));
    CHECK(points.Size() < fine);

    // 곧은 곡선은 선분 하나다.
    const CubicSpline line{{{0, 0}, {10, 10}, {20, 20}, {30, 30}}};
    REQUIRE(FlattenCubicSpline(line, SplineTestTolerance, points));
    CHECK(points.Size() == 2);

    CHECK(FlattenCubicSpline(line, 0, points).Error() == ErrorCode::InvalidArgument);
    CHECK(FlattenCubicSpline({{{0, 0}, {platform::PlatformMath::Infinity<float>(), 0}, {}, {}}}, 1,
                             points)
              .Error() == ErrorCode::InvalidArgument);
}

TEST(UiCore_CubicSplineFromTangentsMatchesHermite) {
    const CubicSpline spline = CubicSpline::FromTangents({0, 0}, {30, 0}, {10, 20}, {0, 60});
    CHECK(spline.points[1] == Vec2(10, 0));
    CHECK(spline.points[2] == Vec2(10, 0));
    CHECK(spline.Evaluate(0) == Vec2(0, 0));
    CHECK(spline.Evaluate(1) == Vec2(10, 20));
}

TEST(UiCore_PaintListSplitsSplinesInWindowPixels) {
    SystemAllocator allocator;
    const CubicSpline spline{{{0, 0}, {50, 0}, {50, 100}, {100, 100}}};
    const auto points = [&](float scale) noexcept -> usize {
        PaintList list(allocator);
        const Geometry geometry = Geometry::Root({100, 100}, {.m00 = scale, .m11 = scale});
        CHECK(list.TryAddSpline(geometry, spline, {}, 0));
        CHECK(list.Boxes().Size() == 1);
        return list.Points().Size();
    };
    // 크게 보이면 더 잘게 나눈다.
    CHECK(points(8) > points(1));

    PaintList list(allocator);
    const LinearColor colors[2]{};
    CHECK(
        list.TryAddSpline(Geometry::Root({1, 1}, {}), spline, {.pointColors = colors}, 0).Error() ==
        ErrorCode::InvalidArgument);
}

} // namespace cubic_spline_tests_file

} // namespace rocks::ui
