#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/SurfaceTraceView.h>
#include <TestSupport/Test.h>

// 광선이 맞은 표면의 물리 재질을 찍는 카메라의 시험이다(Docs/Design/MaterialSystem 21.6절): 깊이
// 범위, 화면의 크기와 축, 깊이의 순서.
namespace rocks::render::surface_trace_view_test {

namespace {

constexpr double RangeTolerance = 1.0e-9;
constexpr double ViewTolerance = 1.0e-6;
constexpr double Reach = 100.0;

BoxSphereBounds<double> BoxAt(const Vec3d& origin, const Vec3d& extent) noexcept {
    return {origin, extent, extent.Length()};
}

bool IsRange(const Optional<SurfaceTraceRange>& range, double nearDistance,
             double farDistance) noexcept {
    return range && math::Abs(range->nearDistance - nearDistance) <= RangeTolerance &&
           math::Abs(range->farDistance - farDistance) <= RangeTolerance;
}

// 원점에서 +X로 가는 광선에 놓인 구간의 결과다.
Optional<SurfaceTraceRange> ClipOfSpan(double from, double to) noexcept {
    Optional<SurfaceTraceRange> surfaces;
    AddSurfaceTraceBounds(
        Vec3d(), Vec3d(1.0, 0.0, 0.0),
        BoxAt(Vec3d(0.5 * (from + to), 7.0, -3.0), Vec3d(0.5 * (to - from), 20.0, 30.0)), surfaces);
    return ClipSurfaceTraceRange(surfaces, Reach);
}

Vec3d TraceClipOf(const RadiaCardView& view, const Vec3d& world) noexcept {
    return view.translatedWorldToClip.TransformPoint(world - view.cameraLocation);
}

} // namespace

// 상자는 광선 방향의 폭으로 재고, 여러 행은 합친다.
TEST(SurfaceTraceView_MeasuresBoundsAlongTheRay) {
    const Vec3d start(1.0e7, -2.0e7, 50.0);
    const Vec3d direction(0.6, 0.0, -0.8);
    Optional<SurfaceTraceRange> surfaces;
    AddSurfaceTraceBounds(start, direction,
                          BoxAt(start + direction * 40.0, Vec3d(5.0, 100.0, 10.0)), surfaces);
    // 0.6 × 5 + 0.8 × 10 = 11이다. 광선과 수직인 폭(100)은 상관없다.
    REQUIRE(surfaces);
    CHECK(math::Abs(surfaces->nearDistance - 29.0) < ViewTolerance);
    CHECK(math::Abs(surfaces->farDistance - 51.0) < ViewTolerance);
    AddSurfaceTraceBounds(start, direction, BoxAt(start + direction * 80.0, Vec3d()), surfaces);
    CHECK(math::Abs(surfaces->nearDistance - 29.0) < ViewTolerance);
    CHECK(math::Abs(surfaces->farDistance - 80.0) < ViewTolerance);
}

// 광선이 닿는 곳만 남기고 앞뒤로 1 cm를 늘린다.
TEST(SurfaceTraceView_ClipsToTheRay) {
    CHECK(IsRange(ClipOfSpan(20.0, 30.0), 19.0, 31.0));
    CHECK(IsRange(ClipOfSpan(-50.0, 30.0), -1.0, 31.0));
    CHECK(IsRange(ClipOfSpan(20.0, 500.0), 19.0, 101.0));
    CHECK(IsRange(ClipOfSpan(-50.0, 500.0), -1.0, 101.0));
    // 광선에 수직인 판은 두께가 없다.
    CHECK(IsRange(ClipOfSpan(40.0, 40.0), 39.0, 41.0));
    // 시작점과 끝점에 닿은 표면이다. 물리 trace의 오차로 조금 벗어나도 그린다.
    CHECK(IsRange(ClipOfSpan(0.0, 0.0), -1.0, 1.0));
    CHECK(IsRange(ClipOfSpan(-0.5, -0.5), -1.0, 0.5));
    CHECK(IsRange(ClipOfSpan(100.5, 100.5), 99.5, 101.0));

    CHECK(!ClipOfSpan(-30.0, -1.5));
    CHECK(!ClipOfSpan(101.5, 130.0));
    CHECK(!ClipSurfaceTraceRange(Optional<SurfaceTraceRange>{}, Reach));
}

// 광선이 화면 가운데를 지나고, 2 cm가 화면을 채우며, 가까운 표면의 깊이가 더 크다.
TEST(SurfaceTraceView_LooksAlongTheRay) {
    const Vec3d start(12345678.0, -8765432.0, 4321.0);
    constexpr SurfaceTraceRange Range{19.0, 59.0};
    for (const Vec3d& direction :
         {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0), Vec3d(0.6, 0.0, 0.8), Vec3d(0.0, 0.0, -1.0),
          Vec3d(0.0, 0.0, 1.0), Vec3d(1.0, 2.0, -2.0) * (1.0 / 3.0)}) {
        const RadiaCardView view = MakeSurfaceTraceView(start, direction, Range);
        const Vec3d nearest = TraceClipOf(view, start + direction * Range.nearDistance);
        const Vec3d middle = TraceClipOf(view, start + direction * 39.0);
        const Vec3d farthest = TraceClipOf(view, start + direction * Range.farDistance);
        CHECK((nearest - Vec3d(0.0, 0.0, 1.0)).Length() < ViewTolerance);
        CHECK((middle - Vec3d(0.0, 0.0, 0.5)).Length() < ViewTolerance);
        CHECK((farthest - Vec3d(0.0, 0.0, 0.0)).Length() < ViewTolerance);

        // view 공간의 축은 서로 수직인 단위 벡터이고 왼손 좌표계다(앞 × 오른쪽 = 위).
        const Vec3d right = view.viewToTranslatedWorld.TransformPoint(Vec3d(1.0, 0.0, 0.0));
        const Vec3d up = view.viewToTranslatedWorld.TransformPoint(Vec3d(0.0, 1.0, 0.0));
        const Vec3d forward = view.viewToTranslatedWorld.TransformPoint(Vec3d(0.0, 0.0, 1.0));
        CHECK((forward - direction).Length() < ViewTolerance);
        CHECK(math::Abs(right.Length() - 1.0) < ViewTolerance);
        CHECK((Cross(forward, right) - up).Length() < ViewTolerance);
        CHECK(up.z > -ViewTolerance);

        // 화면 끝은 광선에서 1 cm다.
        const Vec3d corner = TraceClipOf(view, start + direction * 39.0 + right - up);
        CHECK((corner - Vec3d(1.0, -1.0, 0.5)).Length() < ViewTolerance);
        const Vec3d point = start + direction * 25.0 + right * 0.3 + up * 0.2;
        const Vec3d restored = view.clipToTranslatedWorld.TransformPoint(TraceClipOf(view, point)) +
                               view.cameraLocation;
        CHECK((restored - point).Length() < ViewTolerance);
        CHECK(view.rect.width == 1 && view.rect.height == 1);
    }
}

// 위 벡터는 월드 +Z이고, 똑바로 위나 아래를 보면 +Y다.
TEST(SurfaceTraceView_PicksTheUpVector) {
    constexpr SurfaceTraceRange Range{0.0, 10.0};
    const auto upOf = [&Range](const Vec3d& direction) noexcept {
        return MakeSurfaceTraceView(Vec3d(), direction, Range)
            .viewToTranslatedWorld.TransformPoint(Vec3d(0.0, 1.0, 0.0));
    };
    CHECK((upOf(Vec3d(1.0, 0.0, 0.0)) - Vec3d(0.0, 0.0, 1.0)).Length() < ViewTolerance);
    CHECK((upOf(Vec3d(0.0, 0.0, 1.0)) - Vec3d(0.0, 1.0, 0.0)).Length() < ViewTolerance);
    CHECK((upOf(Vec3d(0.0, 0.0, -1.0)) - Vec3d(0.0, 1.0, 0.0)).Length() < ViewTolerance);
}

} // namespace rocks::render::surface_trace_view_test
