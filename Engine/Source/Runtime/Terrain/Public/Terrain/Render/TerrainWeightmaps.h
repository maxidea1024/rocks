#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 하나가 그릴 weightmap 텍스처와 그 배치다(Docs/Design/Terrain 14.7.2절 — UE
// WeightmapTextures와 WeightmapLayerAllocations). 저장하지 않는 값이다: 에디터는 병합 결과에서
// 만든다. 만든 뒤에는 배치와 텍스처 목록이 바뀌지 않는다. 텍스처의 내용은 칠하면 바뀐다.
//
// 배치를 component 필드에서 읽지 않고 여기에 사본으로 둔다. undo나 병합이 필드를 먼저 바꿔도,
// 텍스처를 다시 만들 때까지 옛 배치와 옛 텍스처를 함께 그린다.
//
// 사용 예(지형 도구가 만들고 component가 쓴다):
//   Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
//   ...
//   auto made = TerrainWeightmaps::Create(component.weightmapLayerAllocations.View(),
//                                         Move(textures));
//   assignment.weightmaps = made.Value();
struct TerrainWeightmaps {
    // 아래 두 값을 복사하고 넘겨받아 만든다. 오류: 배치의 textureIndex가 목록 밖이거나 channel이
    // 0–3 밖, null 텍스처 InvalidArgument, 할당 실패(textures는 비어 있을 수 있다).
    ROCKS_TERRAIN_API static Result<SharedPtr<const TerrainWeightmaps>>
    Create(Span<const TerrainWeightmapAllocation> allocations,
           Array<SharedPtr<TerrainRenderTexture>>&& textures) noexcept;

    // 직접 부르지 않는다(Create가 검사한 값으로 부른다).
    TerrainWeightmaps(Array<TerrainWeightmapAllocation>&& ownAllocations,
                      Array<SharedPtr<TerrainRenderTexture>>&& ownTextures) noexcept
        : allocations(Move(ownAllocations)), textures(Move(ownTextures)) {
    }

    // 배치가 other와 같은지다(layer info, 이름, 텍스처, channel — 순서까지).
    ROCKS_TERRAIN_API bool
    HasAllocations(Span<const TerrainWeightmapAllocation> other) const noexcept;

    Array<TerrainWeightmapAllocation> allocations;
    // component 자기 텍스처 목록이다. 배치의 textureIndex가 이 목록의 번호다. 한 텍스처를 같은
    // proxy의 다른 component와 나눌 수 있다(channel이 겹치지 않는다).
    Array<SharedPtr<TerrainRenderTexture>> textures;
};

} // namespace rocks
