#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// StaticLightingTypes 모듈의 리플렉션 형식(굽기 설정 LightBakeWorldSettings와 그 enum)을 등록한다
// (생성 함수 rocks::generated::StaticLightingTypes::RegisterModuleTypes를 부른다 —
// Docs/Design/Ignis 14.8.1절). World·StaticLighting의 등록이 의존 모듈로 먼저 부르므로 직접 부를
// 일은 이 모듈만 쓰는 시험뿐이다. 실패: 등록 오류를 그대로 돌려준다.
ROCKS_STATICLIGHTINGTYPES_API Result<void>
RegisterStaticLightingTypesTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
