#pragma once

#include "LightmapTextureHandles.h"
#include "StagedVolumePart.h"

#include <AssetRuntime/BulkData.h>
#include <Ignis/BakePublishDesc.h>

namespace rocks::bake_publish {

struct LevelLightingValues;

// Level 하나의 자료를 만드는 입력이다.
struct LevelLightingInput {
    const BakePublishDesc& desc;
    // BakeExtractResult::publishLevels의 번호다.
    uint32 level;
    // 이번 게시의 번호다(LevelLightingData::publishId).
    Guid publishId;
    // 그 Level의 atlas 번호 순서다.
    Span<const LightmapTextureHandles> textures;
    // desc.depthMaps와 같은 순서·길이다. 다른 Level의 것은 비어 있다.
    Span<const BulkDataRef> depthSamples;
    // 그 Level이 가질 볼륨의 몫이다(levelInstance 순서).
    Span<const StagedVolumePart> volumes;
    // 주 Level과 격자가 달라 저장하지 않는 몫이 있다.
    bool isVolumeDropped = false;
};

// Docs/Design/Ignis 14.16.1절 표대로 out을 채운다. out은 갓 만든 값이다. 실패: OutOfMemory.
Result<void> FillLevelLightingValues(const LevelLightingInput& input,
                                     LevelLightingValues& out) noexcept;

} // namespace rocks::bake_publish
