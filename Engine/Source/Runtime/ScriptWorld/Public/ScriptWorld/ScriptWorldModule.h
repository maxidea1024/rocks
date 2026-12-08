#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// ScriptWorld 모듈의 리플렉션 타입(ScriptableComponent — WorldOnly)을 registration에 등록한다. 의존
// 모듈(World)의 타입도 생성 등록 코드가 먼저 등록한다. 이미 등록되어 있으면 아무것도 하지 않는다.
// Sparks 모듈을 등록하기 전에 부른다(Sparks component의 C++ 기반이다). 실패: ModuleRegistration의
// 오류.
//
// 사용 예:
//   auto registered = RegisterScriptWorldTypes(registration);
//   if (!registered) { return registered; }
ROCKS_SCRIPTWORLD_API Result<void>
RegisterScriptWorldTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
