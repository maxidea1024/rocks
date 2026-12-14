#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// PlumeSchema 모듈의 리플렉션 타입(노드 속성 struct·enum — Docs/Design/Plume/
// 06-ScriptGraphAndCompile.ko.md 6.11.3절)을 등록한다. 의존 모듈(NodeGraph·Plume)의 타입도 생성
// 등록 코드가 먼저 등록한다. 이미 등록되어 있으면 아무것도 하지 않는다. 실패: ModuleRegistration의
// 오류.
//
// 사용 예:
//   if (auto registered = RegisterPlumeSchemaTypes(registration); !registered) {
//       return registered;
//   }
ROCKS_PLUMESCHEMA_API Result<void>
RegisterPlumeSchemaTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
