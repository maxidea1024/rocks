#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks::navigation {

// Navigation 모듈 로그 범주다(LoggingSystem — 문구는 영어).
// - LogNavigation: 빌드·질의 거부와 실패 원인.
// - LogNavigationRecast: rcContext로 들어온 Recast 경고·오류.
inline constexpr LogCategory LogNavigation{"Navigation"};
inline constexpr LogCategory LogNavigationRecast{"Navigation.Recast"};

} // namespace rocks::navigation
