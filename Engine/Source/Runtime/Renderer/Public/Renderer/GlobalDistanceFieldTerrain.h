#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

struct TerrainFieldEntry;

// 셰이더가 읽는 지형 하나의 float4 수다(Shared/GlobalDistanceFieldLayout.h의
// GlobalDistanceFieldTerrainFloat4Count).
inline constexpr uint32 GlobalFieldTerrainRowFloat4s = 13;

// 지형 하나를 셰이더가 읽는 값으로 묶는다(Docs/Design/Renderer 37.5s절 3.3). 위치는 모두 center에
// 상대적이고, thickness는 껍질의 두께(cm)다. out은 GlobalFieldTerrainRowFloat4s개다.
ROCKS_RENDERER_API void PackGlobalFieldTerrain(const TerrainFieldEntry& entry, const Vec3d& center,
                                               double thickness,
                                               shader::ShaderFloat4* out) noexcept;

// CPU 대조가 읽는 텍스처다. 두 텍스처 모두 BGRA8의 첫 mip이고 행이 꽉 차 있다.
struct GlobalFieldTerrainImages {
    Span<const uint8> heightmap;
    uint32 heightmapWidth = 0;
    // 구멍이 없으면 비워 둔다.
    Span<const uint8> holes;
    uint32 holesWidth = 0;
    uint32 holesHeight = 0;
};

struct GlobalFieldTerrainDistance {
    // 표면까지의 거리(cm)다. 껍질의 안쪽이 음수다.
    double distance = 0.0;
    // 지형의 밖이거나 구멍이면 거짓이다.
    bool found = false;
};

// 한 점에서 지형까지의 거리다. DistanceField/GlobalDistanceFieldTerrain.rsh와 같은 식을 double로
// 계산한다. 시험이 GPU의 결과와 견주는 데 쓴다.
//
// 사용 예:
//   shader::ShaderFloat4 row[GlobalFieldTerrainRowFloat4s];
//   PackGlobalFieldTerrain(entry, clipmap.center, thickness, row);
//   const auto hit = DistanceToGlobalFieldTerrain(row, images, voxel, position - clipmap.center);
//
// position은 묶을 때의 center에 상대적이고, voxel은 clipmap의 voxel 크기(cm)다. row는
// GlobalFieldTerrainRowFloat4s개다.
ROCKS_RENDERER_API GlobalFieldTerrainDistance DistanceToGlobalFieldTerrain(
    const shader::ShaderFloat4* row, const GlobalFieldTerrainImages& images, double voxel,
    const Vec3d& position) noexcept;

} // namespace rocks::render
