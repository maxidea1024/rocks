#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <RenderData/RenderMeshDesc.h>

namespace rocks::render {

class RenderMaterialTable;
class RenderTerrainTable;
class TerrainFieldScene;

// 위에서 내려다보는 카드 한 장을 놓을 지형 component 하나다(Docs/Design/Renderer 37.5s절 4).
struct RadiaTerrain {
    // RenderTerrainTable의 행과 GPU Scene의 행이다.
    uint32 row = 0;
    uint32 gpuRow = 0;
    Mat4d localToWorld = Mat4d::Identity();
    RenderLocalBounds localBounds;
    // world 상자다.
    Box<double> bounds;
    // local → world의 행렬식이 음수다.
    bool mirrored = false;
    // surface cache의 directional 그림자를 드리운다(TerrainRenderDesc::castShadow).
    bool castShadow = true;
    // 머티리얼을 기다리는 중이라 아직 찍을 수 없다.
    bool waiting = false;
    // 카드에 찍히는 내용(높이, 구멍, 머티리얼)이 바뀌면 달라지는 값이다.
    uint64 contentStamp = 0;
};

// 거리장의 지형 목록에서 카드를 두고(hasCard) 카드에 찍을 표면이 있는 것을 모은다. 그 목록을 쓰므로
// heightmap이 준비된 지형만 든다(RDD167). 투명, 물, Volume 머티리얼의 지형은 뺀다. 오류: 할당 실패.
//
// 사용 예:
//   if (const TerrainFieldScene* fields = distanceFields.FindTerrains(scene.Id())) {
//       (void)BuildRadiaTerrains(*fields, scene.Terrains(), materials, terrains);
//   }
//   input.terrains = terrains.View();
ROCKS_RENDERER_API Result<void> BuildRadiaTerrains(const TerrainFieldScene& fields,
                                                   const RenderTerrainTable& table,
                                                   const RenderMaterialTable& materials,
                                                   Array<RadiaTerrain>& out) noexcept;

} // namespace rocks::render
