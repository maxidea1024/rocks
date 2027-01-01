#pragma once

#include "../../Preview/PreparedBakePreview.h"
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
    // folder가 있고 미리보기를 달라고 했을 때만 만든다. 만들지 못해도 구울 수 있다.
    bake_preview::PreparedBakePreview preview;
    // 지금 저장된 자료가 이 장면을 구운 것이다(BakeCandidateDesc::currentVersion).
    bool isCurrent = false;
};

} // namespace rocks::bake_session
