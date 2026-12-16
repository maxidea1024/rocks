#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

// 흔한 입자 속성 이름 표다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.11-Composition.ko.md
// 컴파일 상수 — PUD103). UE FNiagaraConstants::GetCommonParticleAttributes(Init의 Attributes)와
// 같은 이름·순서 38개다. 속성 기본값 표(PlumeAttributeDefaults.h)와 다르다: ID·UniqueID·
// DataInstance.Alive가 있고 기본값만 있는 Light 셋(Exponent·VolumetricScattering·SpecularScale)은
// 없다. 컴파일러는 이 표와 엔진 상수 표로 "아는 이름"(UE GetKnownConstant)을 가린다 — 노출된 함수
// 매개변수라도 아는 이름이면 호출 핀 대신 매개변수 읽기 규칙으로 읽는다.
//
// 사용 예:
//   if (IsPlumeCommonParticleAttribute("Particles.Position")) { /* 호출 핀을 보지 않는다 */ }
namespace rocks {

inline constexpr usize PlumeCommonParticleAttributeCount = 38;

// 표 전체다(UE 순서). 프로세스 끝까지 유효하다.
ROCKS_PLUME_API Span<const StringView> PlumeCommonParticleAttributes() noexcept;

// 표에 있는 이름인가(byte 비교 — 매개변수 이름은 대소문자를 구별한다).
ROCKS_PLUME_API bool IsPlumeCommonParticleAttribute(StringView name) noexcept;

} // namespace rocks
