// 표면 격자 덮기 시험이다(Docs/Design/Ignis 14.9.9절 "격자 덮기", 결정 IGD59·IGD61): 캔버스와 평가
// 순서, top-left 규칙, 이웃 삼각형의 틈·겹침 없음, 겹친 삼각형의 주인, 덮지 않는 삼각형, 보수적
// 덮기, 무게중심과 가장 가까운 점.
#include "../Private/Surface/BakeGridTriangle.h"
#include "../Private/Surface/BakeSurfaceGrid.h"
#include "../Private/Surface/BakeSurfaceVertices.h"

#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace bake_surface_grid_tests_file {

using namespace rocks::bake_surface;

namespace {

constexpr uint32 Side = 16;
constexpr uint32 Texels = Side * Side;
constexpr uint32 RectIndices[] = {0, 1, 2, 0, 2, 3};

// texel 좌표의 사각형이다(삼각형 둘 — 캔버스와 같은 순서).
struct Rect {
    Vec2 uvs[4];

    Rect(float left, float top, float right, float bottom) noexcept
        : uvs{Vec2(left / Side, top / Side), Vec2(right / Side, top / Side),
              Vec2(right / Side, bottom / Side), Vec2(left / Side, bottom / Side)} {
    }

    BakeGridGeometry Geometry() const noexcept {
        BakeGridGeometry geometry;
        geometry.indices = RectIndices;
        geometry.uvs = uvs;
        geometry.triangleCount = 2;
        return geometry;
    }
};

uint32 OwnedCount(const BakeSurfaceGrid& grid) noexcept {
    uint32 count = 0;
    for (const uint32 owner : grid.owners) {
        count += owner != NoBakeTexelOwner ? 1 : 0;
    }

    return count;
}

bool IsConservative(uint32 owner) noexcept {
    return owner != NoBakeTexelOwner && (owner & ConservativeBakeOwnerBit) != 0;
}

} // namespace

// 캔버스: 모든 texel에 주인이 있고 대각선은 삼각형 0의 왼 변이다. 평가는 tile, quad, 삼각형 순이다.
TEST(BakeSurfaceGrid_Canvas) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    REQUIRE(CoverBakeSurfaceGrid(BakeCanvasGeometry(), Side, false, grid).IsOk());
    CHECK(grid.side == Side);
    REQUIRE(grid.owners.Size() == Texels);
    for (uint32 texel = 0; texel < Texels; ++texel) {
        CHECK(grid.owners[texel] == (texel % Side >= texel / Side ? 0u : 1u));
    }

    // quad 64개 가운데 대각선 여덟은 삼각형 둘로 나뉜다.
    REQUIRE(grid.quads.Size() == 72);
    CHECK(grid.quads[0] == (BakeSurfaceQuad{0, 0, 0, 0b1011, false}));
    CHECK(grid.quads[1] == (BakeSurfaceQuad{0, 0, 1, 0b0100, false}));
    CHECK(grid.quads[2] == (BakeSurfaceQuad{2, 0, 0, 0b1111, false}));
    CHECK(grid.quads[5] == (BakeSurfaceQuad{0, 2, 1, 0b1111, false}));
    // 첫 tile은 평가 20개이고 다음은 오른쪽 tile이다.
    CHECK(grid.quads[20] == (BakeSurfaceQuad{8, 0, 0, 0b1111, false}));
}

// 중심이 왼·위 변 위면 갖고 오른·아래 변 위면 갖지 않는다. 보수적 덮기는 넓이가 겹치는 texel만
// 더하고, 더한 texel마다 평가가 하나다.
TEST(BakeSurfaceGrid_TopLeftAndOverlap) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const Rect rect(0.5f, 0.5f, 2.5f, 2.5f);
    REQUIRE(CoverBakeSurfaceGrid(rect.Geometry(), Side, false, grid).IsOk());
    for (uint32 texel = 0; texel < Texels; ++texel) {
        const bool inside = texel % Side < 2 && texel / Side < 2;
        CHECK((grid.owners[texel] != NoBakeTexelOwner) == inside);
    }

    REQUIRE(CoverBakeSurfaceGrid(rect.Geometry(), Side, true, grid).IsOk());
    uint32 conservative = 0;
    for (uint32 texel = 0; texel < Texels; ++texel) {
        const uint32 x = texel % Side;
        const uint32 y = texel / Side;
        CHECK((grid.owners[texel] != NoBakeTexelOwner) == (x < 3 && y < 3));
        CHECK(IsConservative(grid.owners[texel]) == ((x == 2 && y < 3) || (y == 2 && x < 3)));
        conservative += IsConservative(grid.owners[texel]) ? 1 : 0;
    }

    CHECK(conservative == 5);
    uint32 single = 0;
    for (const BakeSurfaceQuad& quad : grid.quads) {
        const bool oneLane = (quad.lanes & (quad.lanes - 1)) == 0;
        CHECK(!quad.conservative || oneLane);
        single += quad.conservative ? 1 : 0;
    }

    CHECK(single == conservative);

    // 변이 texel 경계에 닿기만 하면 겹침이 아니다.
    const Rect aligned(4.0f, 4.0f, 6.0f, 6.0f);
    REQUIRE(CoverBakeSurfaceGrid(aligned.Geometry(), Side, true, grid).IsOk());
    CHECK(OwnedCount(grid) == 4);
}

// 한 점을 나눠 쓰는 삼각형 넷: 하나씩 덮은 수의 합이 격자와 같고(겹침 없음) 함께 덮으면 빈 texel이
// 없다(틈 없음). 감긴 방향을 뒤집어도 주인이 같다.
TEST(BakeSurfaceGrid_SharedEdges) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const Vec2 centers[] = {Vec2(0.5f, 0.5f), Vec2(0.28125f, 0.71875f), Vec2(0.337f, 0.613f),
                            Vec2(0.9f, 0.05f), Vec2(0.03125f, 0.5f)};
    const uint32 forward[] = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
    const uint32 backward[] = {1, 0, 4, 2, 1, 4, 3, 2, 4, 0, 3, 4};
    for (const Vec2& center : centers) {
        const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(1.0f, 1.0f), Vec2(0.0f, 1.0f),
                            center};
        BakeGridGeometry geometry;
        geometry.indices = forward;
        geometry.uvs = uvs;
        uint32 sum = 0;
        geometry.triangleCount = 1;
        for (uint32 triangle = 0; triangle < 4; ++triangle) {
            geometry.firstTriangle = triangle;
            REQUIRE(CoverBakeSurfaceGrid(geometry, Side, false, grid).IsOk());
            sum += OwnedCount(grid);
        }

        CHECK(sum == Texels);
        geometry.firstTriangle = 0;
        geometry.triangleCount = 4;
        REQUIRE(CoverBakeSurfaceGrid(geometry, Side, false, grid).IsOk());
        CHECK(OwnedCount(grid) == Texels);

        BakeSurfaceGrid flipped(allocator);
        geometry.indices = backward;
        REQUIRE(CoverBakeSurfaceGrid(geometry, Side, false, flipped).IsOk());
        for (uint32 texel = 0; texel < Texels; ++texel) {
            CHECK(flipped.owners[texel] == grid.owners[texel]);
        }
    }
}

// 겹친 삼각형은 번호가 작은 쪽이 갖는다. 번호는 메시 전체 번호다. 뒤 삼각형의 중심 덮기는 앞
// 삼각형의 보수적 덮기보다 먼저다.
TEST(BakeSurfaceGrid_Owners) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const uint32 indices[] = {0, 1, 2, 0, 1, 2, 0, 1, 2};
    const Vec2 uvs[] = {Vec2(0.0f, 0.0f), Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f)};
    BakeGridGeometry geometry;
    geometry.indices = indices;
    geometry.uvs = uvs;
    geometry.firstTriangle = 1;
    geometry.triangleCount = 2;
    REQUIRE(CoverBakeSurfaceGrid(geometry, Side, false, grid).IsOk());
    for (const uint32 owner : grid.owners) {
        CHECK((owner == 1 || owner == NoBakeTexelOwner));
    }

    CHECK(OwnedCount(grid) > 0);

    // 삼각형 0·1은 열 0의 0.1만큼만 덮고 2·3은 격자 전체다.
    const uint32 pairIndices[] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    const Rect sliver(0.0f, 0.0f, 0.1f, 16.0f);
    const Rect full(0.0f, 0.0f, 16.0f, 16.0f);
    const Vec2 pairUvs[] = {sliver.uvs[0], sliver.uvs[1], sliver.uvs[2], sliver.uvs[3],
                            full.uvs[0],   full.uvs[1],   full.uvs[2],   full.uvs[3]};
    geometry.indices = pairIndices;
    geometry.uvs = pairUvs;
    geometry.firstTriangle = 0;
    geometry.triangleCount = 4;
    REQUIRE(CoverBakeSurfaceGrid(geometry, Side, true, grid).IsOk());
    for (const uint32 owner : grid.owners) {
        CHECK((owner == 2 || owner == 3));
    }
}

// texel 중심을 지나지 않는 가는 chart는 보수적 덮기만 갖는다.
TEST(BakeSurfaceGrid_ThinChart) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const Rect strip(3.625f, 2.0f, 3.875f, 10.0f);
    REQUIRE(CoverBakeSurfaceGrid(strip.Geometry(), Side, false, grid).IsOk());
    CHECK(OwnedCount(grid) == 0 && grid.quads.IsEmpty());
    REQUIRE(CoverBakeSurfaceGrid(strip.Geometry(), Side, true, grid).IsOk());
    for (uint32 texel = 0; texel < Texels; ++texel) {
        const uint32 y = texel / Side;
        CHECK(IsConservative(grid.owners[texel]) == (texel % Side == 3 && y >= 2 && y < 10));
    }

    CHECK(grid.quads.Size() == 8);
}

// 넓이 0, 유한하지 않은 UV, 먼 꼭짓점은 아무 texel도 덮지 않는다. 격자 밖은 잘린다.
TEST(BakeSurfaceGrid_SkippedTriangles) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const uint32 indices[] = {0, 1, 2};
    const auto owned = [&](const Vec2& a, const Vec2& b, const Vec2& c) noexcept {
        const Vec2 uvs[] = {a, b, c};
        BakeGridGeometry geometry;
        geometry.indices = indices;
        geometry.uvs = uvs;
        geometry.triangleCount = 1;
        CHECK(CoverBakeSurfaceGrid(geometry, Side, true, grid).IsOk());
        return OwnedCount(grid);
    };
    const Vec2 origin(0.0f, 0.0f);
    const Vec2 right(1.0f, 0.0f);
    CHECK(owned(origin, right, Vec2(0.5f, 0.0f)) == 0);
    CHECK(owned(origin, origin, origin) == 0);
    CHECK(owned(origin, right, Vec2(0.0f, Float16::FromBits(0x7e00).ToFloat())) == 0);
    CHECK(owned(origin, right, Vec2(0.0f, Float16::FromBits(0x7c00).ToFloat())) == 0);
    CHECK(owned(origin, right, Vec2(0.0f, 1.0e6f)) == 0);
    // 2^20 texel 안이면 격자 밖이어도 겹친 부분을 덮는다.
    CHECK(owned(Vec2(-100.0f, -100.0f), Vec2(200.0f, -100.0f), Vec2(-100.0f, 200.0f)) == Texels);
    CHECK(owned(Vec2(2.0f, 2.0f), Vec2(3.0f, 2.0f), Vec2(2.0f, 3.0f)) == 0);
}

TEST(BakeSurfaceGrid_InvalidArguments) {
    SystemAllocator allocator;
    BakeSurfaceGrid grid(allocator);
    const auto rejected = [&](const BakeGridGeometry& geometry, uint32 side) noexcept {
        auto covered = CoverBakeSurfaceGrid(geometry, side, false, grid);
        return !covered && covered.Error() == ErrorCode::InvalidArgument;
    };
    const Rect rect(0.0f, 0.0f, 4.0f, 4.0f);
    CHECK(rejected(rect.Geometry(), 0));
    CHECK(rejected(rect.Geometry(), 15));
    CHECK(rejected(rect.Geometry(), 65536));
    BakeGridGeometry range = rect.Geometry();
    range.firstTriangle = 1;
    CHECK(rejected(range, Side));
    range = rect.Geometry();
    range.firstTriangle = 3;
    range.triangleCount = 0;
    CHECK(rejected(range, Side));
    BakeGridGeometry vertices = rect.Geometry();
    vertices.uvs = Span<const Vec2>(rect.uvs, 3);
    CHECK(rejected(vertices, Side));
}

// 무게중심은 정점에서 (0, 0)·(1, 0)·(0, 1)이고 밖은 외삽이다. 가장 가까운 점은 안이면 그대로다.
TEST(BakeSurfaceGrid_BarycentricsAndClosestPoint) {
    const uint32 indices[] = {0, 1, 2};
    // 두 번째는 감긴 방향이 반대다.
    const Vec2 windings[][3] = {
        {Vec2(0.0f, 0.0f), Vec2(4.0f / Side, 0.0f), Vec2(0.0f, 4.0f / Side)},
        {Vec2(0.0f, 0.0f), Vec2(0.0f, 4.0f / Side), Vec2(4.0f / Side, 0.0f)}};
    for (uint32 winding = 0; winding < 2; ++winding) {
        BakeGridGeometry geometry;
        geometry.indices = indices;
        geometry.uvs = windings[winding];
        geometry.triangleCount = 1;
        BakeGridTriangle triangle;
        REQUIRE(MakeBakeGridTriangle(geometry, 0, Side, triangle));
        const auto weights = [&](double x, double y) noexcept {
            const Vec2 value = BakeGridBarycentrics(triangle, Vec2d(x, y));
            // 감긴 방향이 반대면 두 무게도 바뀐다.
            return winding == 0 ? value : Vec2(value.y, value.x);
        };
        CHECK(weights(0.0, 0.0) == Vec2(0.0f, 0.0f));
        CHECK(weights(4.0, 0.0) == Vec2(1.0f, 0.0f));
        CHECK(weights(1.0, 2.0) == Vec2(0.25f, 0.5f));
        CHECK(weights(-1.0, 5.0) == Vec2(-0.25f, 1.25f));

        const auto closest = [&](double x, double y) noexcept {
            return ClosestBakeGridPoint(triangle, Vec2d(x, y));
        };
        CHECK(closest(1.0, 1.0) == Vec2d(1.0, 1.0));
        CHECK(closest(-1.0, 1.0) == Vec2d(0.0, 1.0));
        CHECK(closest(3.0, 3.0) == Vec2d(2.0, 2.0));
        CHECK(closest(-2.0, -3.0) == Vec2d(0.0, 0.0));
        CHECK(closest(9.0, -1.0) == Vec2d(4.0, 0.0));
    }
}

// 정점 평가 목록은 section이 쓰는 정점을 오름차순으로 한 번씩 담는다.
TEST(BakeSurfaceGrid_CollectVertices) {
    SystemAllocator allocator;
    const uint32 indices[] = {5, 1, 2, 4, 0, 4, 2, 0, 4};
    BakeGridGeometry geometry;
    geometry.indices = indices;
    geometry.firstTriangle = 1;
    geometry.triangleCount = 2;
    Array<uint32> vertices(allocator);
    REQUIRE(CollectBakeSurfaceVertices(geometry, 6, vertices).IsOk());
    REQUIRE(vertices.Size() == 3);
    CHECK((vertices[0] == 0 && vertices[1] == 2 && vertices[2] == 4));

    auto outside = CollectBakeSurfaceVertices(geometry, 4, vertices);
    CHECK((!outside && outside.Error() == ErrorCode::InvalidArgument));
    geometry.triangleCount = 3;
    auto range = CollectBakeSurfaceVertices(geometry, 6, vertices);
    CHECK((!range && range.Error() == ErrorCode::InvalidArgument));
}

} // namespace bake_surface_grid_tests_file
