#pragma once

#include "BakeCandidateDesc.h"
#include "BakeCandidateScene.h"

#include <Core/Result.h>

namespace rocks::bake_extract {

class ExtractGameLane;

} // namespace rocks::bake_extract

namespace rocks::bake_session {

// 장면을 추출하고, 셀을 나누고, 장면 파일을 쓰고, 미리보기를 준비한다(Docs/Design/Ignis 14.20.9절
// IG-V6b "순서"). 굽지 않는 장면(status가 Ok가 아니거나 isCurrent)은 추출만 한다. 추출이 연
// 패키지는 닫지 않는다 (ExtractScene과 같다).
//
// World와 패키지는 lane으로만 만지므로, 맡기는 창구를 주면 어느 스레드에서 불러도 된다. 오류:
// ExtractScene의 오류, OutOfMemory, 폴더와 장면 파일의 IO 오류. 실패하면 out은 비어 있다.
Result<void> BuildBakeCandidate(bake_extract::ExtractGameLane& lane, const BakeCandidateDesc& desc,
                                BakeCandidateScene& out) noexcept;

} // namespace rocks::bake_session
