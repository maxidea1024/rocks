#pragma once

#include <Core/Containers/Span.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks::detail {

// 이 모듈이 게임플레이 디버거에 올리는 항목이다(Docs/Design/GameplayDebugger 4.4절).
ROCKS_SMARTOBJECTS_API Span<const GameplayDebuggerCategoryType>
SmartObjectDebuggerCategories() noexcept;

} // namespace rocks::detail
