#include "SectionTestSupport.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <ProceduralMesh/ConvexSlice.h>
#include <ProceduralMesh/SectionSlice.h>
#include <TestSupport/Test.h>

// 볼록체 자르기 시험이다(Docs/Design/DynamicMesh 3.6·3.7절). 두 볼록체가 같은지는 여러 방향의 가장
// 먼 점까지의 거리로 견준다.
using namespace rocks;
namespace convex_slice_tests_file {
namespace {

const Vec3 UnitCube[] = {Vec3(-10.0f, -10.0f, -10.0f), Vec3(10.0f, -10.0f, -10.0f),
                         Vec3(10.0f, 10.0f, -10.0f),   Vec3(-10.0f, 10.0f, -10.0f),
                         Vec3(-10.0f, -10.0f, 10.0f),  Vec3(10.0f, -10.0f, 10.0f),
                         Vec3(10.0f, 10.0f, 10.0f),    Vec3(-10.0f, 10.0f, 10.0f)};

Vec3d SpiralDirection(usize index, usize count) noexcept {
    const double z = 1.0 - 2.0 * (static_cast<double>(index) + 0.5) / static_cast<double>(count);
    const double radius = math::Sqrt(1.0 - z * z);
    // 황금각으로 돌리면 방향이 고르게 퍼진다.
    const double angle = static_cast<double>(index) * 2.399963229728653;
    return Vec3d(radius * math::Cos(angle), radius * math::Sin(angle), z);
}

double Support(Span<const Vec3> points, const Vec3d& direction) noexcept {
    double best = NumericLimits<double>::Lowest();
    for (const Vec3& point : points) {
        best = math::Max(best, Dot(Vec3d(point), direction));
    }

    return best;
}

bool HaveSameHull(Span<const Vec3> a, Span<const Vec3> b, double tolerance) noexcept {
    constexpr usize DirectionCount = 200;
    for (usize index = 0; index < DirectionCount; ++index) {
        const Vec3d direction = SpiralDirection(index, DirectionCount);
        if (math::Abs(Support(a, direction) - Support(b, direction)) > tolerance) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(ConvexSlice_MatchesTheSlicedMesh) {
    SystemAllocator allocator;
    ProceduralMeshSection box(allocator);
    REQUIRE(procedural_mesh_test::AppendBox(Vec3(), Vec3(10.0f, 10.0f, 10.0f), false, box));
    for (usize index = 0; index < 40; ++index) {
        const Plane<double> plane(SpiralDirection(index, 40),
                                  static_cast<double>(index % 9) * 2.0 - 8.0);
        ProceduralMeshSection kept(allocator);
        ProceduralMeshSection other(allocator);
        Array<SectionSliceEdge> edges(allocator);
        REQUIRE(SliceSection(box, plane, kept, &other, edges));

        const auto matches = [&](const ProceduralMeshSection& mesh,
                                 const Plane<double>& side) -> bool {
            Array<Vec3> expected(allocator);
            for (const ProceduralMeshVertex& vertex : mesh.vertices) {
                if (!expected.TryPushBack(vertex.position)) {
                    return false;
                }
            }

            Array<Vec3> piece(allocator);
            return SliceConvexPoints(Span<const Vec3>(UnitCube), side, piece).IsOk() &&
                   !piece.IsEmpty() && HaveSameHull(piece.View(), expected.View(), 1.0e-3);
        };
        CHECK(matches(kept, plane));
        CHECK(matches(other, plane.Flipped()));
    }
}

TEST(ConvexSlice_KeepsOnlyOuterCrossings) {
    SystemAllocator allocator;
    Array<Vec3> piece(allocator);
    REQUIRE(SliceConvexPoints(Span<const Vec3>(UnitCube), Plane<double>(Vec3d(0.0, 0.0, 1.0), 0.0),
                              piece));
    // 윗면 넷과 옆 모서리의 가운데 넷이다. 대각선이 평면과 만나는 안쪽 점은 없다.
    CHECK(piece.Size() == 8);
}

TEST(ConvexSlice_TiltedPlaneKeepsOnlyCorners) {
    SystemAllocator allocator;
    // 옆면 넷을 비스듬히 자른다. 면마다 만나는 점이 여럿 한 직선에 놓이지만 꼭짓점 넷만 남는다.
    for (usize index = 0; index < 60; ++index) {
        const double angle = static_cast<double>(index) * 0.37;
        auto plane = Plane<double>::TryFromPointNormal(
            Vec3d(0.0, 0.0, static_cast<double>(index % 5) - 2.0),
            Vec3d(math::Cos(angle) * 0.4, math::Sin(angle) * 0.4, 1.0));
        REQUIRE(plane);
        Array<Vec3> piece(allocator);
        REQUIRE(SliceConvexPoints(Span<const Vec3>(UnitCube), plane.Value(), piece));
        CHECK(piece.Size() == 8);
    }
}

TEST(ConvexSlice_WholeAndEmptyPieces) {
    SystemAllocator allocator;
    Array<Vec3> piece(allocator);
    REQUIRE(SliceConvexPoints(Span<const Vec3>(UnitCube),
                              Plane<double>(Vec3d(0.0, 0.0, 1.0), -11.0), piece));
    CHECK(piece.Size() == 8);
    CHECK(HaveSameHull(piece.View(), Span<const Vec3>(UnitCube), 0.0));

    REQUIRE(SliceConvexPoints(Span<const Vec3>(UnitCube), Plane<double>(Vec3d(0.0, 0.0, 1.0), 11.0),
                              piece));
    CHECK(piece.IsEmpty());

    // 윗면이 평면에 닿기만 하면 남는 부피가 없다.
    REQUIRE(SliceConvexPoints(Span<const Vec3>(UnitCube), Plane<double>(Vec3d(0.0, 0.0, 1.0), 10.0),
                              piece));
    CHECK(piece.IsEmpty());

    REQUIRE(SliceConvexPoints({}, Plane<double>(Vec3d(0.0, 0.0, 1.0), 0.0), piece));
    CHECK(piece.IsEmpty());
}

TEST(ConvexSlice_LargestHull) {
    SystemAllocator allocator;
    constexpr usize PointCount = 256;
    constexpr double Radius = 100.0;
    Array<Vec3> sphere(allocator);
    for (usize index = 0; index < PointCount; ++index) {
        REQUIRE(sphere.TryPushBack(Vec3(SpiralDirection(index, PointCount) * Radius)));
    }

    const Plane<double> plane(Vec3d(0.0, 0.0, 1.0), 10.0);
    Array<Vec3> piece(allocator);
    REQUIRE(SliceConvexPoints(sphere.View(), plane, piece));
    CHECK(piece.Size() > PointCount / 4);
    CHECK(piece.Size() < PointCount);
    for (const Vec3& point : piece) {
        CHECK(plane.SignedDistance(Vec3d(point)) > -1.0e-3);
        CHECK(Vec3d(point).Length() < Radius + 1.0e-3);
    }
}

TEST(ConvexSlice_RejectsBadInputAndAllowsAliasing) {
    SystemAllocator allocator;
    const Plane<double> plane(Vec3d(0.0, 0.0, 1.0), 0.0);
    Array<Vec3> piece(allocator);
    REQUIRE(piece.TryAppend(Span<const Vec3>(UnitCube)));
    CHECK(
        SliceConvexPoints(piece.View(), Plane<double>(Vec3d(0.0, 0.0, 3.0), 0.0), piece).Error() ==
        ErrorCode::InvalidArgument);
    const Vec3 bad[] = {Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f)};
    CHECK(SliceConvexPoints(Span<const Vec3>(bad), plane, piece).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(piece.Size() == 8);

    REQUIRE(SliceConvexPoints(piece.View(), plane, piece));
    CHECK(piece.Size() == 8);
    for (const Vec3& point : piece) {
        CHECK(point.z >= 0.0f);
    }
}

} // namespace convex_slice_tests_file
