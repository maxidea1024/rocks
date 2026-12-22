#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// GameplayStateTree 모듈의 리플렉션 형식(컴포넌트 스키마·노드·enum)을 등록한다(생성 함수
// rocks::generated::GameplayStateTree::RegisterModuleTypes를 부른다 — 의존 모듈 형식도 함께).
// 엔진은 모듈 로더가 등록하므로 엔진 밖 Registry(시험·도구)가 부른다. 실패: 등록 오류를 그대로
// 돌려준다.
//
// 사용 예:
//   ModuleRegistration registration(types, allocator);
//   if (auto registered = RegisterGameplayStateTreeTypes(registration); !registered) {
//       return registered;
//   }
ROCKS_GAMEPLAYSTATETREE_API Result<void>
RegisterGameplayStateTreeTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
