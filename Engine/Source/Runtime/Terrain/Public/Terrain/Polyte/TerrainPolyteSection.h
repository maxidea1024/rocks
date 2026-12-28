#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Terrain/Render/TerrainMaterialInstance.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// Polyte 메시의 섹션 하나가 그리는 머티리얼과 그것을 만든 입력이다(Docs/Design/Terrain 16.7절).
// 섹션 하나가 지형 component 하나다. 입력이 그대로면 instance를 다시 쓴다.
struct TerrainPolyteSection {
    // 그리는 동안 component와 따로 잡는 텍스처다. heightmap이 null이면 잡은 것이 없다.
    SharedPtr<TerrainRenderTexture> heightmap;
    SharedPtr<const TerrainWeightmaps> weightmaps;
    // 잡은 렌더 연결의 번호다(RenderTerrainScene::ConnectionSerial).
    uint64 connectionSerial = 0;
    // 조합의 값 글이다(TerrainPolyteCombination::layers).
    String combination{TerrainAllocator()};
    // instance에 넣은 proxy 값의 번호다(TerrainProxy::MaterialParameterRevision).
    uint64 materialParameterRevision = 0;
    TerrainMaterialInstance instance;
};

} // namespace rocks
