#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// blackboard 로그 범주다(UE LogBehaviorTree 중 blackboard 몫 — Docs/Design/AiRuntime 2장).
inline constexpr LogCategory LogBlackboard{"Blackboard"};

// behavior tree 로그 범주다(UE LogBehaviorTree — Docs/Design/AiRuntime 3장).
inline constexpr LogCategory LogBehaviorTree{"BehaviorTree"};

} // namespace rocks
