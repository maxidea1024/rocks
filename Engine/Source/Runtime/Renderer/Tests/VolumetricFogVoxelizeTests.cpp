#include <Core/Math/MathUtility.h>
#include <Renderer/VolumetricFogGrid.h>
#include <Renderer/VolumetricFogVoxelize.h>
#include <TestSupport/Test.h>

// VF5a 시험이다(Docs/Design/Renderer 40.5i절): atlas 배치·tile 왕복, 경계 구 → Z slice 범위.
namespace rocks::test {
namespace volumetric_fog_voxelize_tests_file {

// 시험 격자(UE 기본 16 px·64 slice, 256 × 128 view)와 atlas 최대 폭이다.
const IntVec3 VoxelizeGrid(16, 8, 64);
constexpr uint32 VoxelizeMaxWidth = 128;

render::VolumetricFogView MakeVoxelizeVolume() noexcept {
    render::VolumetricFogView volume;
    volume.enabled = true;
    volume.grid = VoxelizeGrid;
    volume.pixelSize = 16;
    volume.nearPlane = 10.0;
    volume.farPlane = 6000.0;
    volume.zParams = render::VolumetricFogGridZParams(volume.nearPlane, volume.farPlane,
                                                      static_cast<uint32>(VoxelizeGrid.z), 32.0f);
    return volume;
}

} // namespace volumetric_fog_voxelize_tests_file

using namespace volumetric_fog_voxelize_tests_file;

// atlas: 한 행 tile 수 = floor(128 ÷ 16) = 8, 행 = 64 ÷ 8 = 8, 크기 128 × 64다. tile 원점과 texel →
// (slice, 셀)은 서로 역이다. 빈 격자는 빈 배치이고, 최대 폭이 격자보다 좁아도 한 행에 하나는 둔다.
TEST(Renderer_VolumetricFogVoxelAtlas) {
    const render::VolumetricFogVoxelAtlas atlas =
        render::ComputeVolumetricFogVoxelAtlas(VoxelizeGrid, VoxelizeMaxWidth);
    CHECK(atlas.tilesPerRow == 8 && atlas.extent == IntVec2(128, 64));
    CHECK(render::VolumetricFogVoxelTileOrigin(atlas, 0) == IntVec2(0, 0));
    CHECK(render::VolumetricFogVoxelTileOrigin(atlas, 9) == IntVec2(16, 8));
    bool roundTrip = true;
    for (uint32 slice = 0; slice < static_cast<uint32>(VoxelizeGrid.z); ++slice) {
        const IntVec2 origin = render::VolumetricFogVoxelTileOrigin(atlas, slice);
        const render::VolumetricFogVoxelCell cell =
            render::VolumetricFogVoxelCellAt(atlas, origin + IntVec2(3, 5));
        roundTrip = roundTrip && cell.slice == slice && cell.cell == IntVec2(3, 5);
    }

    CHECK(roundTrip);
    CHECK(render::ComputeVolumetricFogVoxelAtlas(IntVec3(0, 8, 64), VoxelizeMaxWidth).extent ==
          IntVec2(0, 0));
    const render::VolumetricFogVoxelAtlas narrow =
        render::ComputeVolumetricFogVoxelAtlas(VoxelizeGrid, 8);
    CHECK(narrow.tilesPerRow == 1 && narrow.extent == IntVec2(16, 8 * 64));
    // slice가 한 행보다 적으면 열은 slice 수만큼이다.
    CHECK(render::ComputeVolumetricFogVoxelAtlas(IntVec3(16, 8, 3), VoxelizeMaxWidth).extent ==
          IntVec2(48, 8));
}

// slice 범위: 경계 구 깊이 ± 반경의 slice(0 쪽 버림)를 [0, z − 1]로 자른다. 근평면 앞·원평면 너머로
// 넘쳐도 적어도 한 slice이고, 볼륨 안개가 꺼졌으면 비어 있다.
TEST(Renderer_VolumetricFogSliceRange) {
    const render::VolumetricFogView volume = MakeVoxelizeVolume();
    const auto sliceOf = [&](double depth) noexcept {
        return static_cast<int32>(render::VolumetricFogZSliceFromDepth(depth, volume.zParams));
    };
    const render::VolumetricFogSliceRange middle =
        render::ComputeVolumetricFogSliceRange(volume, 2000.0, 300.0);
    CHECK(!middle.empty);
    CHECK(static_cast<int32>(middle.nearSlice) == sliceOf(1700.0));
    CHECK(static_cast<int32>(middle.nearSlice + middle.count - 1) == sliceOf(2300.0));
    const render::VolumetricFogSliceRange beyond =
        render::ComputeVolumetricFogSliceRange(volume, 100000.0, 10.0);
    CHECK(beyond.nearSlice == 63 && beyond.count == 1);
    const render::VolumetricFogSliceRange behind =
        render::ComputeVolumetricFogSliceRange(volume, -500.0, 100.0);
    CHECK(behind.nearSlice == 0 && behind.count == 1);
    render::VolumetricFogView off = volume;
    off.enabled = false;
    CHECK(render::ComputeVolumetricFogSliceRange(off, 2000.0, 300.0).empty);
}

} // namespace rocks::test
