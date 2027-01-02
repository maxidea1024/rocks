#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <MeshRepresentation/TriangleBvh.h>
#include <RenderBase/LcgFractionStream.h>
#include <TestSupport/Test.h>

// 삼각형 BVH 시험이다(Docs/Design/Renderer 37.5a절 RDD1): 두 질의를 모든 삼각형을 다른 식으로
// 계산한 답과 대조하고, 모서리·꼭짓점·나란한 광선과 빈 입력을 본다.
using namespace rocks;
namespace triangle_bvh_tests_file {
namespace {

constexpr double Tolerance = 1.0e-9;

struct Soup {
    explicit Soup(Allocator& allocator) noexcept : positions(allocator), indices(allocator) {
    }

    Array<Vec3> positions;
    Array<uint32> indices;
};

float Next(render::LcgFractionStream& random, float low, float high) noexcept {
    return low + (high - low) * random.NextFraction();
}

Vec3 NextPoint(render::LcgFractionStream& random, float extent) noexcept {
    const float x = Next(random, -extent, extent);
    const float y = Next(random, -extent, extent);
    const float z = Next(random, -extent, extent);
    return Vec3(x, y, z);
}

// 흩어진 삼각형 count개다(크기는 spread 안).
bool MakeSoup(uint32 seed, uint32 count, float spread, Soup& out) noexcept {
    render::LcgFractionStream random(seed);
    for (uint32 triangle = 0; triangle < count; ++triangle) {
        const Vec3 center = NextPoint(random, 100.0f);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const auto index = static_cast<uint32>(out.positions.Size());
            if (!out.positions.TryPushBack(center + NextPoint(random, spread)) ||
                !out.indices.TryPushBack(index)) {
                return false;
            }
        }
    }

    return true;
}

double SegmentDistanceSquared(const Vec3d& point, const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d along = b - a;
    const double length = along.LengthSquared();
    const double t = length > 0.0 ? math::Clamp(Dot(point - a, along) / length, 0.0, 1.0) : 0.0;
    return (point - (a + along * t)).LengthSquared();
}

// 세 모서리와, 면 위에 내린 발이 삼각형 안이면 면까지의 거리 가운데 가장 작은 값이다.
double ReferenceDistanceSquared(const Vec3d& point, const Vec3d& a, const Vec3d& b,
                                const Vec3d& c) noexcept {
    double best = math::Min(
        SegmentDistanceSquared(point, a, b),
        math::Min(SegmentDistanceSquared(point, b, c), SegmentDistanceSquared(point, c, a)));
    const Vec3d normal = Cross(b - a, c - a);
    const double area = normal.LengthSquared();
    if (area > 0.0) {
        const Vec3d offset = point - a;
        const double height = Dot(offset, normal);
        const Vec3d foot = point - normal * (height / area);
        if (Dot(Cross(b - a, foot - a), normal) >= 0.0 &&
            Dot(Cross(c - b, foot - b), normal) >= 0.0 &&
            Dot(Cross(a - c, foot - c), normal) >= 0.0) {
            best = math::Min(best, height * height / area);
        }
    }

    return best;
}

// 무게중심 좌표를 푸는 교차다. 맞으면 참이고 t와 뒷면 여부를 채운다.
bool ReferenceHit(const Vec3d& origin, const Vec3d& direction, const Vec3d& a, const Vec3d& b,
                  const Vec3d& c, double& t, bool& backFace) noexcept {
    const Vec3d ab = b - a;
    const Vec3d ac = c - a;
    const Vec3d p = Cross(direction, ac);
    const double determinant = Dot(ab, p);
    if (determinant == 0.0) {
        return false;
    }

    const Vec3d offset = origin - a;
    const double u = Dot(offset, p) / determinant;
    const Vec3d q = Cross(offset, ab);
    const double v = Dot(direction, q) / determinant;
    t = Dot(ac, q) / determinant;
    backFace = Dot(Cross(ac, ab), direction) > 0.0;
    return u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t >= 0.0 && t <= 1.0;
}

Vec3d Corner(const Soup& soup, usize triangle, usize corner) noexcept {
    return Vec3d(soup.positions[soup.indices[triangle * 3 + corner]]);
}

} // namespace

TEST(TriangleBvh_MatchesEveryTriangle) {
    SystemAllocator allocator;
    constexpr uint32 Counts[] = {1, 3, 5, 64, 700};
    for (const uint32 count : Counts) {
        Soup soup(allocator);
        REQUIRE(MakeSoup(count, count, 12.0f, soup));
        TriangleBvh bvh(allocator);
        REQUIRE(bvh.Build(soup.positions.View(), soup.indices.View()));
        CHECK(bvh.TriangleCount() == count);
        render::LcgFractionStream random(count + 1);
        uint32 hits = 0;
        for (uint32 query = 0; query < 300; ++query) {
            const Vec3d point(NextPoint(random, 130.0f));
            double expected = 40.0 * 40.0;
            for (usize triangle = 0; triangle < count; ++triangle) {
                expected =
                    math::Min(expected, ReferenceDistanceSquared(point, Corner(soup, triangle, 0),
                                                                 Corner(soup, triangle, 1),
                                                                 Corner(soup, triangle, 2)));
            }

            CHECK(math::Abs(math::Sqrt(bvh.ClosestDistanceSquared(point, 40.0 * 40.0)) -
                            math::Sqrt(expected)) < 1.0e-6);

            const Vec3d direction(NextPoint(random, 200.0f));
            uint32 nearest = TriangleBvhNoTriangle;
            double nearestT = 2.0;
            bool nearestBack = false;
            for (usize triangle = 0; triangle < count; ++triangle) {
                double t = 0.0;
                bool back = false;
                if (ReferenceHit(point, direction, Corner(soup, triangle, 0),
                                 Corner(soup, triangle, 1), Corner(soup, triangle, 2), t, back) &&
                    t < nearestT) {
                    nearest = static_cast<uint32>(triangle);
                    nearestT = t;
                    nearestBack = back;
                }
            }

            const TriangleBvhHit hit = bvh.ClosestHit(point, direction);
            CHECK(hit.triangle == nearest);
            if (nearest != TriangleBvhNoTriangle && hit.triangle == nearest) {
                ++hits;
                CHECK(math::Abs(hit.distance - nearestT) < Tolerance);
                CHECK(hit.backFace == nearestBack);
            }
        }

        // 삼각형이 많으면 맞은 광선도 있어야 시험이 뜻이 있다.
        CHECK(count < 700 || hits > 50);
    }
}

// 시작 거리와 건너뛸 삼각형을 준 질의가 전수 계산과 같다. 이어 부르면 광선이 지나는 삼각형을 가까운
// 순서로 모두 만난다.
TEST(TriangleBvh_ClosestHitAfter) {
    SystemAllocator allocator;
    constexpr uint32 Count = 700;
    Soup soup(allocator);
    REQUIRE(MakeSoup(9, Count, 25.0f, soup));
    TriangleBvh bvh(allocator);
    REQUIRE(bvh.Build(soup.positions.View(), soup.indices.View()));
    render::LcgFractionStream random(10);
    uint32 longest = 0;
    for (uint32 query = 0; query < 200; ++query) {
        const Vec3d origin(NextPoint(random, 130.0f));
        const Vec3d direction(NextPoint(random, 300.0f));
        double minimum = 0.0;
        uint32 skip = TriangleBvhNoTriangle;
        uint32 steps = 0;
        while (steps <= Count) {
            uint32 nearest = TriangleBvhNoTriangle;
            double nearestT = 2.0;
            for (usize triangle = 0; triangle < Count; ++triangle) {
                double t = 0.0;
                bool back = false;
                if (triangle != skip &&
                    ReferenceHit(origin, direction, Corner(soup, triangle, 0),
                                 Corner(soup, triangle, 1), Corner(soup, triangle, 2), t, back) &&
                    t >= minimum && t < nearestT) {
                    nearest = static_cast<uint32>(triangle);
                    nearestT = t;
                }
            }

            const TriangleBvhHit hit = bvh.ClosestHitAfter(origin, direction, minimum, skip);
            CHECK(hit.triangle == nearest);
            if (hit.triangle == TriangleBvhNoTriangle || hit.triangle != nearest) {
                break;
            }

            CHECK(hit.distance >= minimum && math::Abs(hit.distance - nearestT) < Tolerance);
            minimum = hit.distance;
            skip = hit.triangle;
            ++steps;
        }

        longest = math::Max(longest, steps);
    }

    CHECK(longest >= 5);
}

// 두 삼각형으로 나눈 사각형이다: 대각선·모서리·꼭짓점을 지나는 광선도 맞고, 같은 거리면 번호가 작은
// 삼각형이다. 면과 나란한 광선은 맞지 않는다.
TEST(TriangleBvh_SharedEdgesAndParallelRays) {
    SystemAllocator allocator;
    const Vec3 positions[] = {Vec3(-1.0f, -1.0f, 0.0f), Vec3(1.0f, -1.0f, 0.0f),
                              Vec3(1.0f, 1.0f, 0.0f), Vec3(-1.0f, 1.0f, 0.0f)};
    // Cross(c − a, b − a)가 +Z다.
    const uint32 indices[] = {0, 2, 1, 0, 3, 2};
    TriangleBvh bvh(allocator);
    REQUIRE(bvh.Build(Span<const Vec3>(positions), Span<const uint32>(indices)));

    constexpr double Points[][2] = {{0.0, 0.0},  {0.25, 0.25}, {-1.0, -1.0},
                                    {1.0, 1.0},  {1.0, 0.3},   {0.3, -1.0},
                                    {-1.0, 0.7}, {0.1, 0.1},   {-0.7, -0.7}};
    for (const auto& point : Points) {
        const Vec3d above(point[0], point[1], 2.0);
        const TriangleBvhHit down = bvh.ClosestHit(above, Vec3d(0.0, 0.0, -4.0));
        CHECK(down.triangle != TriangleBvhNoTriangle);
        CHECK(math::Abs(down.distance - 0.5) < Tolerance && !down.backFace);
        const Vec3d below(point[0], point[1], -2.0);
        const TriangleBvhHit up = bvh.ClosestHit(below, Vec3d(0.0, 0.0, 4.0));
        CHECK(up.triangle != TriangleBvhNoTriangle && up.backFace);
        CHECK(bvh.ClosestDistanceSquared(above, 100.0) == 4.0);
    }

    // 대각선 위는 두 삼각형이 같은 거리다.
    CHECK(bvh.ClosestHit(Vec3d(0.0, 0.0, 2.0), Vec3d(0.0, 0.0, -4.0)).triangle == 0);
    // 닿지 않는 길이, 바깥, 면과 나란한 광선이다.
    CHECK(bvh.ClosestHit(Vec3d(0.0, 0.0, 2.0), Vec3d(0.0, 0.0, -1.9)).triangle ==
          TriangleBvhNoTriangle);
    CHECK(bvh.ClosestHit(Vec3d(1.1, 0.0, 2.0), Vec3d(0.0, 0.0, -4.0)).triangle ==
          TriangleBvhNoTriangle);
    CHECK(bvh.ClosestHit(Vec3d(-3.0, 0.0, 0.0), Vec3d(6.0, 0.0, 0.0)).triangle ==
          TriangleBvhNoTriangle);
    // 제한보다 멀면 제한 값이다.
    CHECK(bvh.ClosestDistanceSquared(Vec3d(0.0, 0.0, 50.0), 9.0) == 9.0);
}

// 같은 자리에 겹친 삼각형이 많으면 나눌 자리가 없어도 만들어지고 번호가 가장 작은 것이 맞는다.
TEST(TriangleBvh_CoincidentTrianglesAndEmptyInput) {
    SystemAllocator allocator;
    Array<uint32> indices(allocator);
    const Vec3 positions[] = {Vec3(0.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                              Vec3(0.0f, 1.0f, 0.0f)};
    for (uint32 copy = 0; copy < 1000; ++copy) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            REQUIRE(indices.TryPushBack(corner));
        }
    }

    TriangleBvh bvh(allocator);
    REQUIRE(bvh.Build(Span<const Vec3>(positions), indices.View()));
    CHECK(bvh.ClosestHit(Vec3d(0.2, 0.2, 1.0), Vec3d(0.0, 0.0, -2.0)).triangle == 0);

    REQUIRE(bvh.Build(Span<const Vec3>(positions), Span<const uint32>()));
    CHECK(bvh.TriangleCount() == 0);
    CHECK(bvh.ClosestDistanceSquared(Vec3d(0.0, 0.0, 0.0), 4.0) == 4.0);
    CHECK(bvh.ClosestHit(Vec3d(0.0, 0.0, 1.0), Vec3d(0.0, 0.0, -2.0)).triangle ==
          TriangleBvhNoTriangle);
    CHECK(bvh.Build(Span<const Vec3>(positions), Span<const uint32>(indices.Data(), 4)).Error() ==
          ErrorCode::InvalidArgument);
}

// 한쪽 면만 보는 질의는 그쪽 면 가운데 가장 가까운 것이다. 겹친 앞뒤 면도 가려 낸다.
TEST(TriangleBvh_ClosestHitOfOneSide) {
    SystemAllocator allocator;
    constexpr uint32 Count = 700;
    Soup soup(allocator);
    REQUIRE(MakeSoup(11, Count, 25.0f, soup));
    TriangleBvh bvh(allocator);
    REQUIRE(bvh.Build(soup.positions.View(), soup.indices.View()));
    render::LcgFractionStream random(12);
    for (uint32 query = 0; query < 200; ++query) {
        const Vec3d origin(NextPoint(random, 130.0f));
        const Vec3d direction(NextPoint(random, 300.0f));
        for (uint32 side = 0; side < 2; ++side) {
            uint32 nearest = TriangleBvhNoTriangle;
            double nearestT = 2.0;
            for (usize triangle = 0; triangle < Count; ++triangle) {
                double t = 0.0;
                bool back = false;
                if (ReferenceHit(origin, direction, Corner(soup, triangle, 0),
                                 Corner(soup, triangle, 1), Corner(soup, triangle, 2), t, back) &&
                    back == (side == 1) && t < nearestT) {
                    nearest = static_cast<uint32>(triangle);
                    nearestT = t;
                }
            }

            const TriangleBvhHit hit = bvh.ClosestHit(
                origin, direction, side == 1 ? TriangleBvhSide::Back : TriangleBvhSide::Front);
            CHECK(hit.triangle == nearest &&
                  (nearest == TriangleBvhNoTriangle || hit.backFace == (side == 1)));
        }
    }
}

// 상자에 드는 잎만 모아 보아도 그 안의 선분은 같은 삼각형을 같은 거리에서 맞는다.
TEST(TriangleBvh_CollectedLeavesMatchTheTree) {
    SystemAllocator allocator;
    Soup soup(allocator);
    REQUIRE(MakeSoup(5, 900, 12.0f, soup));
    TriangleBvh bvh(allocator);
    REQUIRE(bvh.Build(soup.positions.View(), soup.indices.View()));
    render::LcgFractionStream random(17);
    TriangleBvh::Leaf leaves[256];
    uint32 hits = 0;
    uint32 most = 0;
    for (uint32 box = 0; box < 300; ++box) {
        const float half = box % 2 == 0 ? 3.0f : 20.0f;
        const Vec3 center = NextPoint(random, 100.0f);
        const Vec3d low = Vec3d(center) - Vec3d(half, half, half);
        const Vec3d high = Vec3d(center) + Vec3d(half, half, half);
        const uint32 count = bvh.CollectLeaves(low, high, leaves);
        REQUIRE(count <= 256);
        most = math::Max(most, count);
        for (uint32 query = 0; query < 30; ++query) {
            const Vec3d origin(center + NextPoint(random, half));
            const Vec3d direction = Vec3d(center + NextPoint(random, half)) - origin;
            TriangleBvhHit found;
            found.distance = 1.0;
            for (uint32 index = count; index > 0; --index) {
                bvh.HitLeaf(leaves[index - 1], origin, direction, found);
            }

            const TriangleBvhHit wanted = bvh.ClosestHit(origin, direction);
            CHECK(found.triangle == wanted.triangle);
            if (wanted.triangle != TriangleBvhNoTriangle) {
                ++hits;
                CHECK(found.distance == wanted.distance && found.backFace == wanted.backFace);
            }
        }
    }

    CHECK(hits > 200 && most > 8);
    // 넘치면 담을 수 있는 수보다 하나 많게 답한다.
    const Vec3d wide(200.0, 200.0, 200.0);
    CHECK(bvh.CollectLeaves(-wide, wide, Span<TriangleBvh::Leaf>(leaves, 8)) == 9);
    CHECK(bvh.CollectLeaves(wide, wide * 2.0, leaves) == 0);
    TriangleBvh empty(allocator);
    REQUIRE(empty.Build({}, {}));
    CHECK(empty.CollectLeaves(-wide, wide, leaves) == 0);
}

} // namespace triangle_bvh_tests_file
