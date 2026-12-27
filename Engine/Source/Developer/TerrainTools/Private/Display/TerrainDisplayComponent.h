#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>
#include <World/Materials/SceneMaterialRef.h>

#include "TerrainDisplayBrush.h"

namespace rocks::terrain {

// 표시가 쓰고 있는 렌더 텍스처 하나다(TerrainRenderTexture::Acquire와 Release의 짝).
struct TerrainDisplayTextureUse {
    SharedPtr<TerrainRenderTexture> texture;
    uint64 connection = 0;
};

// component 하나에 보인 표시와, 그 표시를 정한 값이다(Docs/Design/Terrain 7.8.4절). 보낸 표시
// 자체는 TerrainComponent::EditorDisplay()에 있다.
struct TerrainDisplayComponent {
    // 바탕(LOD마다) + 기여, 영역이나 mask, component 선택, component 붓이다.
    static constexpr usize MaxMaterials = TerrainDisplayMaterials::LodColorCount + 4;
    static constexpr usize MaxWeightmaps = 3;

    ObjectHandle component{};
    // 색인의 칸 키다.
    IntVec2 key{};

    // 표시를 정할 때 본 값이다. 달라지면 다시 정한다.
    uint64 regionSeen = 0;
    uint64 editSeen = 0;
    bool selectedSeen = false;
    int32 forcedLodSeen = -1;
    // 배치와 텍스처 목록은 만든 뒤 바뀌지 않으므로, 쥐고 있는 동안 같은 포인터면 같은 값이다.
    SharedPtr<const TerrainWeightmaps> weightmapsSeen;

    // 지금 표시가 보이는 붓이다.
    TerrainDisplayBrush brush = TerrainDisplayBrush::None;
    // 지금 표시가 쓰는 나누어 쓰는 머티리얼과 weightmap 텍스처다.
    InlineArray<RuntimeMaterialId, MaxMaterials> materials;
    InlineArray<TerrainDisplayTextureUse, MaxWeightmaps> weightmaps;

    // 표시 텍스처다(R 선택 영역, G 기여). 필요할 때만 있다.
    TerrainDisplayTextureUse data;
    // R에 든 영역의 번호다(0이면 들지 않았다).
    uint64 regionStored = 0;
    // 기여를 계산한 대상 번호와 편집 번호다(대상 번호 0이면 계산하지 않았다).
    uint64 contributionTarget = 0;
    uint64 contributionEdit = 0;
    // 계산한 기여에 0이 아닌 값이 있는지다. 거짓이면 G에 쓰지 않았다.
    bool hasContribution = false;
};

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
