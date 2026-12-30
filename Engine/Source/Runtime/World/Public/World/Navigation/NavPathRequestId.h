#pragma once

#include <Base/Types.h>

namespace rocks {

// 비동기 경로 찾기 요청 표지다(Docs/Design/Navigation 6.5절 NV6c —
// NavigationSystem::FindPathAsync). 0은 없음이다.
using NavPathRequestId = uint64;

inline constexpr NavPathRequestId InvalidNavPathRequestId = 0;

} // namespace rocks
