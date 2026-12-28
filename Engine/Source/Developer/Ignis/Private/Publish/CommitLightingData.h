#pragma once

#include "../Lightmap/BakeVolumeMismatch.h"
#include "PublishTarget.h"
#include "SavedLightmapTexture.h"

#include <Ignis/BakePublishDesc.h>

namespace rocks::bake_publish {

struct CommitLightingDesc {
    const BakePublishDesc& publish;
    // BakeExtractResult::publishLevels의 번호다.
    uint32 level = 0;
    // 이번 게시의 번호다(LevelLightingData::publishId).
    Guid publishId;
    const PublishTarget& target;
    // 그 Level의 저장한 텍스처 전부와 atlas 수다.
    Span<const SavedLightmapTexture> textures;
    uint32 atlasCount = 0;
    // publish.volume의 몫마다의 판정이다(CheckVolumeParts). Grid인 몫은 저장하지 않는다.
    Span<const BakeVolumeMismatch> volumeMismatches;
};

// LevelLightingData를 고쳐 저장한다(Docs/Design/Ignis 14.16.2절 3 — 게시의 확정). 자료와 텍스처
// 패키지는 열린 채 남는다. 실패하면 자료를 이전 내용으로 되돌린다. 없던 자료면 저장하지 않은 새
// 패키지가 남을 수 있다.
//
// 실패: CapacityExceeded(텍스처가 너무 많음), CorruptData(만든 값이 자료의 규칙에 어긋나거나 HQ
// 계수가 없는 atlas가 있음), PermissionDenied(자료를 고칠 수 없음), 그 밖은
// EditorPackageSet::Open·Create· Save의 오류다.
Result<void> CommitLightingData(const CommitLightingDesc& desc) noexcept;

} // namespace rocks::bake_publish
