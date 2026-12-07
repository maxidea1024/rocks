#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// WorldBody 모듈의 리플렉션 타입(본문 표 struct와 codec enum — Docs/Design/Prefab 11.2절)을
// 등록한다. 의존 모듈(AssetRuntime)의 타입도 생성 등록 코드가 먼저 등록한다. 이미 등록되어 있으면
// 아무것도 하지 않는다. 실패: ModuleRegistration의 오류.
//
// 사용 예:
//   auto registered = RegisterWorldBodyTypes(registration);
//   if (!registered) { return registered; }
ROCKS_WORLDBODY_API Result<void> RegisterWorldBodyTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
