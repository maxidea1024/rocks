#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Terrain/Render/TerrainMaterialInstance.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 지형 component가 렌더 장면에 보낸 상태다(Docs/Design/Terrain 3.10.2절 "보낸 상태"). component
// 자리가 새 heightmap으로 바뀌어도 옛 heightmap은 여기서 놓을 때까지 산다. proxy나 지형 색인이 먼저
// 사라져도 이 값만으로 되돌릴 수 있다.
struct TerrainRenderState {
    // 잡고 있는 heightmap이다(보내지 않았으면 null).
    SharedPtr<TerrainRenderTexture> heightmap;
    // 그리고 있는 weightmap 묶음이다(없으면 null). 보낸 동안 그 텍스처를 모두 잡고 있다.
    SharedPtr<const TerrainWeightmaps> weightmaps;
    // 보낸 머티리얼이다(원본 목록 순). combination은 그 조합의 값 글이다. 둘과 위 텍스처,
    // 아래 번호가 그대로면 다음 보내기가 instance를 다시 쓴다.
    Array<TerrainMaterialInstance> materials{TerrainAllocator()};
    String combination{TerrainAllocator()};
    // 그 머티리얼에 넣은 proxy 값의 번호다(TerrainProxy::MaterialParameterRevision).
    uint64 materialParameterRevision = 0;
    // 렌더 장면의 component handle이다(보내지 않았으면 null).
    SlotHandle component{};
    // 보낸 렌더 연결 번호다(RenderTerrainScene::ConnectionSerial).
    uint64 connectionSerial = 0;
    // 들어간 LOD 그룹의 키(0이면 그룹 없음)와 그때 정한 격자 좌표다.
    uint32 lodGroupKey = 0;
    IntVec2 gridCoord{};

    bool IsSent() const noexcept {
        return !component.IsNull();
    }
};

} // namespace rocks
