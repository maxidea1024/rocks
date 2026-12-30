#pragma once

#include <Core/Diagnostics/Log.h>

namespace rocks {

// gameplay task 로그 범주다(UE LogGameplayTasks — Docs/Design/AiRuntime 7장). AI task(Ai 모듈)도
// 같은 범주로 쓴다(UE AITask_MoveTo와 같다).
inline constexpr LogCategory LogGameplayTasks{"GameplayTasks"};

} // namespace rocks
