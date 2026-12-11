#pragma once

#include <Base/Types.h>

namespace rocks {

// crowd agent 등록 표지다(Docs/Design/Navigation 7.3절 ND40 — NavCrowd::RegisterAgent). 0은
// 없음이다. 해제한 표지는 다시 쓰지 않는다.
using NavCrowdAgentId = uint64;

inline constexpr NavCrowdAgentId InvalidNavCrowdAgentId = 0;

} // namespace rocks
