#pragma once

#include <Core/Containers/Span.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks::detail {

// 이 모듈이 게임플레이 디버거에 올리는 항목이다(Docs/Design/GameplayDebugger 4.3절).
ROCKS_ABILITIES_API Span<const GameplayDebuggerCategoryType> AbilitiesDebuggerCategories() noexcept;

} // namespace rocks::detail
