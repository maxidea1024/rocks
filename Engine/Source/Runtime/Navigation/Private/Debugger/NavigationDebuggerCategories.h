#pragma once

#include <Core/Containers/Span.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks::navigation {

// 이 모듈이 게임플레이 디버거에 올리는 항목이다(Docs/Design/GameplayDebugger 4.5절).
ROCKS_NAVIGATION_API Span<const GameplayDebuggerCategoryType>
NavigationDebuggerCategories() noexcept;

} // namespace rocks::navigation
