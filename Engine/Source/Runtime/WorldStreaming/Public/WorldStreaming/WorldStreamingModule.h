#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// WorldStreaming 모듈의 리플렉션 형식(StreamingSourceComponent)을 등록한다. 엔진은 모듈이 시작할 때
// 스스로 등록하므로, TypeRegistry를 직접 만드는 도구와 시험이 부른다.
//
// 사용 예:
//   if (auto registered = RegisterWorldStreamingTypes(registration); !registered) {
//       return registered;
//   }
//
// 오류: 등록 오류를 그대로 돌려준다.
ROCKS_WORLDSTREAMING_API Result<void>
RegisterWorldStreamingTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
