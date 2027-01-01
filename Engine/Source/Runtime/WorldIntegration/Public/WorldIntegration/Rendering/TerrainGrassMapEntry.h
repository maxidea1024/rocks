#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <World/Terrain/SceneTerrainGrassMap.h>
#include <WorldIntegration/Rendering/ReadbackRequestState.h>

namespace rocks {

// 지형 grass map 요청 하나다(ReadbackRequestQueue의 항목 — Docs/Design/Renderer 55.7절 TNR10).
struct ROCKS_WORLDINTEGRATION_API TerrainGrassMapEntry {
    explicit TerrainGrassMapEntry(Allocator& allocator) noexcept : result(allocator) {
    }

    // 그림을 result의 세 배열로 푼다. 오류: DecodeTerrainGrassMap의 오류.
    Result<void> Decode(Span<const uint8> pixels) noexcept;
    void ClearResult() noexcept;

    ReadbackRequestState state = ReadbackRequestState::Waiting;
    SlotHandle component;
    SceneTerrainGrassMapRequest wanted;
    // component 한 변의 정점 수다.
    uint32 verts = 0;
    // 요청한 때의 번호다. packet에 실을 때 하나라도 다르면 요청한 데이터가 아니다.
    uint64 valueSerial = 0;
    uint64 textureSerial = 0;
    // 머티리얼 에셋의 값(MaterialRenderInfo::revision)과 런타임 머티리얼의 값이다.
    uint64 materialRevision = 0;
    uint64 materialVersion = 0;
    // 요청 번호는 result.request다.
    SceneTerrainGrassMap result;
};

} // namespace rocks
