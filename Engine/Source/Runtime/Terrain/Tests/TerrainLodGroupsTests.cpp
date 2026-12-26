// 지형 LOD 그룹 격자와 heightmap 값 시험이다(Docs/Design/Terrain 3.10.2절 TN4b): 반올림한 좌표,
// 마지막 component가 나간 뒤 새 원점, 다른 해상도 Warning 한 번, 잘못된 배치 거부, heightmap 만들기
// 검사와 mip 사슬 byte 수.
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainLodGroups.h>
#include <TestSupport/Test.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_lod_groups_tests_file {

namespace {

constexpr uint32 LodGroupKey = 4;
constexpr double LodGroupSide = 6300.0;

TerrainLodGroupPlacement LodGroupPlacementAt(double x, double y, int32 resolution = 64) noexcept {
    TerrainLodGroupPlacement placement;
    placement.center = Vec3d(x, y, 0.0);
    placement.axisX = Vec3d(LodGroupSide, 0.0, 0.0);
    placement.axisY = Vec3d(0.0, LodGroupSide, 0.0);
    placement.resolution = resolution;
    return placement;
}

} // namespace

TEST(Terrain_LodGroupsRoundToTheFirstComponent) {
    TerrainTestLogs logs;
    TerrainLodGroups groups;
    auto origin = groups.Join(LodGroupKey, LodGroupPlacementAt(100.0, 100.0));
    REQUIRE(origin);
    CHECK(origin.Value() == IntVec2(0, 0));
    // 칸의 0.4만큼 어긋나도 가까운 칸이다.
    auto near = groups.Join(
        LodGroupKey, LodGroupPlacementAt(100.0 - LodGroupSide * 2.4, 100.0 + LodGroupSide * 0.6));
    REQUIRE(near);
    CHECK(near.Value() == IntVec2(-2, 1));
    CHECK(groups.ComponentCount(LodGroupKey) == 2 && groups.ComponentCount(LodGroupKey + 1) == 0);

    // 해상도가 다르면 그룹마다 한 번만 알린다.
    REQUIRE(groups.Join(LodGroupKey, LodGroupPlacementAt(0.0, 0.0, 128)));
    REQUIRE(groups.Join(LodGroupKey, LodGroupPlacementAt(0.0, 0.0, 128)));
    CHECK(logs.Warnings() == 1);

    // 원점은 마지막 component가 나가면 잊는다.
    for (uint32 left = 0; left < 4; ++left) {
        groups.Leave(LodGroupKey);
    }

    groups.Leave(LodGroupKey);
    CHECK(groups.ComponentCount(LodGroupKey) == 0);
    auto fresh = groups.Join(LodGroupKey, LodGroupPlacementAt(LodGroupSide * 5.0, 0.0));
    REQUIRE(fresh);
    CHECK(fresh.Value() == IntVec2(0, 0));
}

TEST(Terrain_LodGroupsRejectInvalidPlacements) {
    TerrainLodGroups groups;
    CHECK(groups.Join(0, LodGroupPlacementAt(0.0, 0.0)).Error() == ErrorCode::InvalidArgument);
    TerrainLodGroupPlacement flat = LodGroupPlacementAt(0.0, 0.0);
    flat.axisY = Vec3d();
    CHECK(groups.Join(LodGroupKey, flat).Error() == ErrorCode::InvalidArgument);
    CHECK(groups.ComponentCount(LodGroupKey) == 0);
    REQUIRE(groups.Join(LodGroupKey, LodGroupPlacementAt(0.0, 0.0)));
    // 렌더 격자 한계(2^24칸) 밖이다.
    CHECK(groups.Join(LodGroupKey, LodGroupPlacementAt(LodGroupSide * 1.0e8, 0.0)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(groups.ComponentCount(LodGroupKey) == 1);
}

TEST(Terrain_HeightmapCreateChecksTheChain) {
    CHECK(TerrainRenderTexture::MipChainByteSize(IntVec2(4, 4), 2) == 80);
    CHECK(TerrainRenderTexture::MipChainByteSize(IntVec2(16, 8), 4) == (128 + 32 + 8 + 2) * 4);
    Array<uint8> chain(TerrainAllocator());
    REQUIRE(chain.TryResize(80));
    CHECK(TerrainRenderTexture::Create(IntVec2(4, 4), 1, Move(chain)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(TerrainRenderTexture::Create(IntVec2(4, 4), 4, Move(chain)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(TerrainRenderTexture::Create(IntVec2(0, 4), 1, Move(chain)).Error() ==
          ErrorCode::InvalidArgument);
    // 거부한 사슬은 그대로다.
    REQUIRE(chain.Size() == 80);
    auto made = TerrainRenderTexture::Create(IntVec2(4, 4), 2, Move(chain));
    REQUIRE(made);
    CHECK(made.Value()->Size() == IntVec2(4, 4) && made.Value()->MipCount() == 2);
    CHECK(made.Value()->UserCount() == 0 && made.Value()->RenderTexture().IsNull());
    // 렌더 장면 없이도 CPU 사슬은 바뀐다. mip마다 나누어떨어지지 않는 영역은 거부다.
    uint8 region[(4 + 1) * 4] = {};
    region[0] = 9;
    CHECK(made.Value()->UpdateRegion(nullptr, IntVec2(1, 0), 2, region).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(made.Value()->UpdateRegion(nullptr, IntVec2(2, 2), 2, region));
    CHECK(made.Value()->MipChain()[(2 * 4 + 2) * 4] == 9);
}

} // namespace rocks::test::terrain_lod_groups_tests_file
