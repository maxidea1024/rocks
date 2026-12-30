#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/RadiaSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

class RenderLightTable;

// surface cache가 추적하는 directional 광원의 그림자 격자다(Docs/Design/Renderer 37.5i절). 광원에서
// 본 평면을 타일로 나누고 타일마다 걸치는 거리장 객체를 모은다. 중심은 첫 Radia view의 카메라다.
// 셰이더 짝은 Radia/RadiaShadowGrid.rsh다.
//
// 광원 공간: axisX·axisY·toLight가 축이고 그 카메라가 원점인 직교 공간(cm)이다.
struct RadiaShadowGrid {
    Vec3d axisX;
    Vec3d axisY;
    // 광원 쪽 단위 벡터다.
    Vec3d toLight;
    // 격자가 덮는 정사각형의 반 크기와, 덮는 가장 낮은 자리까지의 거리다.
    double radius = 0.0;
    uint32 tilesPerSide = 0;
    uint32 firstTile = 0;
    // surface cache 광원 자료(RadiaLights)의 번호다.
    uint32 light = 0;

    uint32 TileCount() const noexcept {
        return tilesPerSide * tilesPerSide;
    }
};

// 한 프레임의 격자들이다.
struct RadiaShadowGrids {
    // Shared/RadiaShadowLayout.h의 RadiaShadowMaxGrids다.
    static constexpr usize MaxGrids = 4;

    RadiaShadowGrid grids[MaxGrids];
    usize count = 0;

    Span<const RadiaShadowGrid> View() const noexcept {
        return Span<const RadiaShadowGrid>(grids, count);
    }
};

// 광원 하나의 격자다. toLight는 0이 아닌 벡터이고, tileSize는 타일의 목표 크기(cm)다. 한 변의 타일
// 수는 64의 배수로 올리므로 실제 타일은 목표보다 작을 수 있고, 256개를 넘으면 더 크다.
ROCKS_RENDERER_API RadiaShadowGrid MakeRadiaShadowGrid(const Vec3d& toLight, double radius,
                                                       float tileSize) noexcept;

// 그림자를 드리우는 directional 광원마다의 격자다. directional은 광원 자료에 넣은 순서의 행이고,
// farthestExtent는 surface cache가 덮는 가장 먼 거리(cm — 전역 거리장 마지막 clipmap의 반 크기)다.
// 설정이 끄면 비운다.
//
// 사용 예:
//   RadiaShadowGrids grids;
//   BuildRadiaShadowGrids(scene.Lights(), directional, settings, layout.Extent(last), grids);
ROCKS_RENDERER_API void BuildRadiaShadowGrids(const RenderLightTable& lights,
                                              Span<const uint32> directional,
                                              const RadiaLightingSettings& settings,
                                              double farthestExtent,
                                              RadiaShadowGrids& out) noexcept;

// 셰이더가 읽는 행(RadiaShadowGridFloat4Count개)이다.
ROCKS_RENDERER_API void PackRadiaShadowGrid(const RadiaShadowGrid& grid,
                                            Span<shader::ShaderFloat4> out) noexcept;

// 한 프레임의 버퍼 크기다.
struct RadiaShadowCapacity {
    uint32 tiles = 0;
    // 묶음 목록과 객체 목록의 칸 수다.
    uint32 blocks = 0;
    uint32 listed = 0;
};

ROCKS_RENDERER_API RadiaShadowCapacity RadiaShadowCapacityOf(Span<const RadiaShadowGrid> grids,
                                                             uint32 objectCount,
                                                             uint32 objectsPerTile) noexcept;

// ---- 셰이더 판정의 CPU 짝(시험) ----

// 객체의 거리장 상자를 광원 공간으로 옮긴 것이다.
struct RadiaShadowBox {
    Vec3d center;
    // 축에 나란한 상자의 반 크기와, 세 축의 반 모서리다.
    Vec3d halfSize;
    Vec3d edges[3];
};

// objectRow는 DistanceFieldScene::Rows의 객체 하나다.
ROCKS_RENDERER_API RadiaShadowBox ProjectRadiaShadowBox(const RadiaShadowGrid& grid,
                                                        Span<const shader::ShaderFloat4> objectRow,
                                                        const Vec3d& cameraLocation) noexcept;

// (tileX, tileY)에서 시작하는 한 변 tiles개의 정사각형이 상자의 그림자와 만나는가다.
ROCKS_RENDERER_API bool RadiaShadowTilesTouch(const RadiaShadowGrid& grid,
                                              const RadiaShadowBox& box, uint32 tileX, uint32 tileY,
                                              uint32 tiles) noexcept;

// 카메라에 상대적인 위치가 드는 타일이다(firstTile을 더한 번호). 격자 밖이면 거짓이다.
ROCKS_RENDERER_API bool FindRadiaShadowTile(const RadiaShadowGrid& grid, const Vec3d& position,
                                            uint32& tile) noexcept;

} // namespace rocks::render
