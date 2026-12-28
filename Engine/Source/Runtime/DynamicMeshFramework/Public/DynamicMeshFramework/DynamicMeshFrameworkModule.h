#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// DynamicMeshFramework 모듈의 리플렉션 형식을 등록한다(의존 모듈 형식도 함께). 엔진은 모듈 로더가
// 등록하므로 엔진 밖 Registry(시험·도구)가 부른다. 실패: 등록 오류를 그대로 돌려준다.
//
// 사용 예:
//   ModuleRegistration registration(types, allocator);
//   if (auto registered = RegisterDynamicMeshFrameworkTypes(registration); !registered) {
//       return registered;
//   }
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
RegisterDynamicMeshFrameworkTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
