#include <Base/InitializerList.h>
#include <Core/Math/ConvexHull2D.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 2D 볼록 껍질 시험이다(ConvexHull2D.h — Docs/Design/Plume 10.13.2절, UE
// ComputeConvexHullLegacy2와 같은 번호·차례): 빈 점, 점 하나, 사각형과 안쪽 점, 시작점 동점,
// 일직선·같은 점 퇴화의 끝남, 반대각선 일직선의 실패, 이전 내용 지우기.
using namespace rocks;
namespace convex_hull_2d_tests_file {

namespace {

bool SameHull(const Array<int32>& hull, std::initializer_list<int32> expected) noexcept {
    if (hull.Size() != expected.size()) {
        return false;
    }

    usize index = 0;
    for (const int32 value : expected) {
        if (hull[index] != value) {
            return false;
        }

        ++index;
    }

    return true;
}

} // namespace

TEST(Core_ConvexHull2DEmptyAndSingle) {
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(), hull));
    CHECK(hull.IsEmpty());

    const Vec2d single[] = {Vec2d(2.0, 1.0)};
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(single, 1), hull));
    CHECK(SameHull(hull, {0}));
}

TEST(Core_ConvexHull2DSquareWithInterior) {
    // 사각형 넷 + 안쪽 점: UE 차례는 시작 (0,0)에서 (0,1)·(1,1)·(1,0)이다(안쪽 점 빠짐).
    const Vec2d points[] = {Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(1.0, 1.0), Vec2d(0.0, 1.0),
                            Vec2d(0.5, 0.5)};
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(points, 5), hull));
    CHECK(SameHull(hull, {0, 3, 2, 1}));
}

TEST(Core_ConvexHull2DLeftmostTie) {
    // X가 같으면 Y가 작은 점이 시작점이다.
    const Vec2d points[] = {Vec2d(0.0, 1.0), Vec2d(0.0, 0.0), Vec2d(1.0, 0.0)};
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(points, 3), hull));
    CHECK(SameHull(hull, {1, 0, 2}));
}

TEST(Core_ConvexHull2DDegenerateTerminates) {
    // 일직선: UE 판정은 끝 점을 넘지 않고 시작점으로 돌아온다(끝 점 하나 빠짐 — UE와 같다).
    const Vec2d line[] = {Vec2d(0.0, 0.0), Vec2d(1.0, 0.0), Vec2d(2.0, 0.0)};
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(line, 3), hull));
    CHECK(SameHull(hull, {0, 1}));

    // 같은 점 둘: 두 번호 모두 지나 시작점으로 돌아온다.
    const Vec2d same[] = {Vec2d(3.0, 3.0), Vec2d(3.0, 3.0)};
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(same, 2), hull));
    CHECK(SameHull(hull, {0, 1}));
}

TEST(Core_ConvexHull2DAntiDiagonalFails) {
    // 시작점이 0번이 아닌 일직선(행 우선 반대각선): UE 판정은 0·1 사이를 돌고 시작점(2)으로
    // 돌아오지 않는다 — 점 수를 넘으면 InvalidArgument, out은 빈다(PUD209).
    const Vec2d points[] = {Vec2d(0.5, 0.0), Vec2d(0.25, 0.25), Vec2d(0.0, 0.5)};
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(hull.TryPushBack(9));
    auto computed = ComputeConvexHull2D(Span<const Vec2d>(points, 3), hull);
    REQUIRE(!computed);
    CHECK(computed.Error() == ErrorCode::InvalidArgument);
    CHECK(hull.IsEmpty());
}

TEST(Core_ConvexHull2DClearsPrevious) {
    SystemAllocator allocator;
    Array<int32> hull(allocator);
    REQUIRE(hull.TryPushBack(7));
    REQUIRE(ComputeConvexHull2D(Span<const Vec2d>(), hull));
    CHECK(hull.IsEmpty());
}

} // namespace convex_hull_2d_tests_file
