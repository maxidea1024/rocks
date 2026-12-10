#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// Navigation 모듈의 리플렉션 형식(설정 struct·분할 enum)을 등록한다(생성 함수
// rocks::generated::Navigation::RegisterModuleTypes를 부른다). 실패: 등록 오류를 그대로 돌려준다.
ROCKS_NAVIGATION_API Result<void>
RegisterNavigationTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
