#pragma once

#include "../BakeRevisionFolder.h"

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/UniquePtr.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks::bake_session {

// 추출해서 구울 준비가 된 장면이다(BuildBakeCandidate).
struct BakeCandidateScene {
    UniquePtr<BakeExtractResult> extracted;
    // extracted의 status가 Ok일 때만 있다. 도는 시도와 같은 장면이면 folder가 비고
    // extracted->scene도 비어 있다.
    ContentHash revision;
    BakeRevisionFolder folder;
    // 지금 저장된 자료가 이 장면을 구운 것이다(BakeCandidateDesc::currentVersion).
    bool isCurrent = false;
};

} // namespace rocks::bake_session
