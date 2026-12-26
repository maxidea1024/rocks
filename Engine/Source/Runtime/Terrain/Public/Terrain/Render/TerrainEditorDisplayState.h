#pragma once

#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Terrain/SceneTerrainOverlay.h>

namespace rocks {

// 지형 component가 기억하는 편집 표시다(Docs/Design/Renderer 45.2.14절 TNR5). component를 렌더
// 장면에 새로 넣을 때 다시 보낸다. 저장하지 않으며 에디터 데이터 빌드에서만 채워진다.
struct TerrainEditorDisplayState {
    // 원래 머티리얼 대신 그릴 머티리얼이다(LOD n은 min(n, 수 - 1)번).
    Array<SceneMaterialRef> baseMaterials{TerrainAllocator()};
    Array<SceneTerrainOverlay> overlays{TerrainAllocator()};

    bool IsEmpty() const noexcept {
        return baseMaterials.IsEmpty() && overlays.IsEmpty();
    }
};

} // namespace rocks
