#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Math/CubicBezier.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>

// CubicBezierTessellate 시험이다(Docs/Design/EngineRuntime 42.4.3절 — UE
// UE::CubicBezier::Tessellate 규칙).
namespace rocks::test {
namespace math_cubic_bezier_tests_file {

namespace {

constexpr double BezierNaN = platform::PlatformMath::QuietNaN<double>();

// 휜 곡선 하나다(위로 볼록한 아치 — 절반 지점은 (150, 75, 0)).
struct ArchCurve {
    Vec3d p0 = Vec3d(0.0, 0.0, 0.0);
    Vec3d p1 = Vec3d(0.0, 100.0, 0.0);
    Vec3d p2 = Vec3d(300.0, 100.0, 0.0);
    Vec3d p3 = Vec3d(300.0, 0.0, 0.0);
};

usize ArchPointCount(double tolerance, int32 maxLevel = CubicBezierMaxTessellateLevel) noexcept {
    SystemAllocator allocator;
    Array<Vec3d> points(allocator);
    const ArchCurve arch;
    auto added =
        CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, tolerance, maxLevel);
    return added ? points.Size() : 0;
}

} // namespace

TEST(CubicBezier_StraightCurveAddsOnlyEndPoint) {
    SystemAllocator allocator;
    Array<Vec3d> points(allocator);
    const Vec3d start(10.0, 20.0, 30.0);
    const Vec3d end(110.0, 20.0, 30.0);
    REQUIRE(CubicBezierTessellate(points, start, Vec3d(40.0, 20.0, 30.0), Vec3d(70.0, 20.0, 30.0),
                                  end, 0.001));
    REQUIRE(points.Size() == 1);
    CHECK(points[0] == end);
}

TEST(CubicBezier_AppendsAfterExistingPointsWithoutFirstPoint) {
    SystemAllocator allocator;
    Array<Vec3d> points(allocator);
    const Vec3d marker(-5.0, -5.0, -5.0);
    REQUIRE(points.TryPushBack(marker));
    const ArchCurve arch;
    REQUIRE(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, 0.0, 3));
    // tolerance 0이면 휜 곡선은 끝까지 나눈다 — 2^3 점, 첫 점 p0은 없다.
    REQUIRE(points.Size() == 1 + 8);
    CHECK(points[0] == marker);
    CHECK(!(points[1] == arch.p0));
    CHECK(points[4] == Vec3d(150.0, 75.0, 0.0));
    CHECK(points[8] == arch.p3);
}

TEST(CubicBezier_ToleranceControlsPointCount) {
    // 느슨하면 끝점 하나, 조이면 늘고, 상한은 2^maxLevel이다.
    CHECK(ArchPointCount(1000.0) == 1);
    const usize coarse = ArchPointCount(50.0);
    const usize medium = ArchPointCount(5.0);
    const usize fine = ArchPointCount(0.5);
    CHECK(coarse > 1);
    CHECK(coarse <= medium);
    CHECK(medium < fine);
    CHECK(fine <= 64);
    CHECK(ArchPointCount(0.0) == 64);
    CHECK(ArchPointCount(0.0, 0) == 1);
    CHECK(ArchPointCount(0.0, CubicBezierTessellateLevelLimit) ==
          (static_cast<usize>(1) << CubicBezierTessellateLevelLimit));
}

TEST(CubicBezier_DegenerateCurveAddsEndPoint) {
    // 끝점이 1e-4 안이면 조절점이 멀어도 끝점 하나다(UE IsNearlyZero).
    SystemAllocator allocator;
    Array<Vec3d> points(allocator);
    const Vec3d start(1.0, 2.0, 3.0);
    const Vec3d end(1.00005, 2.0, 3.0);
    REQUIRE(CubicBezierTessellate(points, start, Vec3d(500.0, 0.0, 0.0), Vec3d(0.0, 500.0, 0.0),
                                  end, 0.0));
    REQUIRE(points.Size() == 1);
    CHECK(points[0] == end);
}

TEST(CubicBezier_InvalidArgumentsLeaveOutputUnchanged) {
    SystemAllocator allocator;
    Array<Vec3d> points(allocator);
    REQUIRE(points.TryPushBack(Vec3d(1.0, 1.0, 1.0)));
    const ArchCurve arch;
    const Vec3d bad(BezierNaN, 0.0, 0.0);
    auto expectInvalid = [&](Result<void> result) noexcept {
        CHECK(!result && result.Error() == ErrorCode::InvalidArgument);
        CHECK(points.Size() == 1);
    };
    expectInvalid(CubicBezierTessellate(points, bad, arch.p1, arch.p2, arch.p3, 1.0));
    expectInvalid(CubicBezierTessellate(points, arch.p0, bad, arch.p2, arch.p3, 1.0));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, bad, arch.p3, 1.0));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, bad, 1.0));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, BezierNaN));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, -1.0));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, 1.0, -1));
    expectInvalid(CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, 1.0,
                                        CubicBezierTessellateLevelLimit + 1));
}

TEST(CubicBezier_AllocationFailureRestoresOutput) {
    SystemAllocator backing;
    NFailAllocator allocator(backing);
    Array<Vec3d> points(allocator);
    const Vec3d marker(7.0, 8.0, 9.0);
    REQUIRE(points.TryPushBack(marker));
    const ArchCurve arch;
    // 64점을 붙이려면 용량을 늘려야 한다 — 그 뒤 할당은 모두 실패한다.
    allocator.FailFromAttempt(1);
    auto added = CubicBezierTessellate(points, arch.p0, arch.p1, arch.p2, arch.p3, 0.0);
    allocator.DisableFailure();
    CHECK(!added && added.Error() == ErrorCode::OutOfMemory);
    REQUIRE(points.Size() == 1);
    CHECK(points[0] == marker);
}

} // namespace math_cubic_bezier_tests_file
} // namespace rocks::test
