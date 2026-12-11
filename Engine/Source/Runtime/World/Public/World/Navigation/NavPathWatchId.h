#pragma once

#include <Base/Types.h>

namespace rocks {

// 경로 관찰 표지다(Docs/Design/Navigation 6.4절 NV6b — NavigationSystem::WatchPath). 0은 없음이다.
using NavPathWatchId = uint64;

inline constexpr NavPathWatchId InvalidNavPathWatchId = 0;

} // namespace rocks
