#pragma once

#include <Core/Result.h>
#include <Object/ModuleRegistration.h>

namespace rocks {

// EnginePlume 모듈의 리플렉션 타입(EffectComponent·EffectActor·EffectTickBehavior·
// EffectOcclusionQueryMode·EffectWarmupOverride·EffectPoolMethod·EffectAttachLocation —
// Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.12절·08.24절)을 등록한다.
// 시험·도구가 엔진 없이 타입을 등록할 때 부른다(엔진은 모듈 타입 등록기로 자동 등록한다). 의존
// 모듈(World·Plume)의 타입도 생성 등록 코드가 먼저 등록한다. 이미 등록되어 있으면 아무것도 하지
// 않는다. 실패: ModuleRegistration의 오류.
//
// 사용 예:
//   if (auto registered = RegisterEnginePlumeTypes(registration); !registered) { return registered;
//   }
ROCKS_ENGINEPLUME_API Result<void>
RegisterEnginePlumeTypes(ModuleRegistration& registration) noexcept;

} // namespace rocks
