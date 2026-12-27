#pragma once

#include <Core/Containers/Span.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>

namespace rocks::animation_debug {

// 이 모듈이 게임플레이 디버거에 올리는 항목이다(Docs/Design/AnimationGraph 20.5절).
ROCKS_ANIMATIONDEBUG_API Span<const GameplayDebuggerCategoryType>
AnimationDebuggerCategories() noexcept;

} // namespace rocks::animation_debug
