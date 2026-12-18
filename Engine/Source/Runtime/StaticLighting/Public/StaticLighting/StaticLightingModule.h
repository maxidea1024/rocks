#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// StaticLighting 모듈의 리플렉션 형식(굽기 키, 라이트맵 atlas·인스턴스·광원·볼륨 라이트맵 자료,
// 레벨 조명 자료 에셋 LevelLightingData)을 등록한다(생성 함수
// rocks::generated::StaticLighting::RegisterModuleTypes를 부른다 — Docs/Design/Ignis 14.6절).
// 실패: 등록 오류를 그대로 돌려준다.
ROCKS_STATICLIGHTING_API Result<void>
RegisterStaticLightingTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
