#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Attenuation 모듈의 리플렉션 형식을 등록한다(Docs/Design/InputActions 10.2절). 이 모듈을 쓰는
// 모듈의 등록이 먼저 부르므로, 직접 부를 일은 이 모듈만 쓰는 시험뿐이다. 실패: 등록 오류를 그대로
// 돌려준다.
ROCKS_ATTENUATION_API Result<void>
RegisterAttenuationTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
