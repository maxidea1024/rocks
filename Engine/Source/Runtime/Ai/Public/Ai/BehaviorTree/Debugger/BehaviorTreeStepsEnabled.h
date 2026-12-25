#pragma once

#include <Base/Compiler.h>

namespace rocks {

// behavior tree의 단계를 모으는 구성인지다(UE USE_BEHAVIORTREE_DEBUGGER — Docs/Design/AiRuntime
// 17.2절). Release에서는 듣는 쪽이 생기지 않는다.
inline constexpr bool BehaviorTreeStepsEnabled = ROCKS_BUILD_RELEASE == 0;

} // namespace rocks
