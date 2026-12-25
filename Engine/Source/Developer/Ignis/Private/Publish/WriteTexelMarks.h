#pragma once

#include <Core/Containers/Array.h>
#include <Ignis/BakePublishDesc.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkAtlas.h>

namespace rocks::bake_publish {

// 게시한 Level 하나의 texel 상태 파일을 쓴다(Docs/Design/Ignis 14.19.6절). atlases는
// LevelLightingData::atlases와 같은 순서이고, 가져간다. publishId는 그 자료의 것이다. atlas에 들지
// 못한 할당은 여기서 센다.
//
// 실패: InvalidArgument(상태가 atlas의 크기와 맞지 않거나 결과에 할당의 texel 수가 없음),
// OutOfMemory, 그 밖은 파일을 쓰는 오류다. 실패하면 이전 파일이 그대로 남는다. 그 파일은
// publishId가 달라 읽는 쪽이 거른다.
Result<void> WriteTexelMarks(const BakePublishDesc& desc, uint32 level, const Guid& publishId,
                             Array<ignis::LightmapTexelMarkAtlas>&& atlases) noexcept;

} // namespace rocks::bake_publish
