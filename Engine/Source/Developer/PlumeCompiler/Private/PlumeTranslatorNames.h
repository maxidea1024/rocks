#pragma once

#include <Core/Text/StringView.h>

// 번역기의 매개변수 이름 마디 상수와 첫 마디
// 비교다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.7절 이름 별칭·즉시 상수). 호출
// 별칭(PlumeScriptTranslatorCalls.cpp)과 즉시 상수·Assignment (PlumeScriptTranslatorRapid.cpp)가
// 같이 쓴다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

inline constexpr StringView TranslatorNameSeparator = ".";
inline constexpr StringView TranslatorModuleNamespace = "Module";
inline constexpr StringView TranslatorStackContextNamespace = "StackContext";
// 입자 단계의 문맥 이름공간이다(UE StackContextMapping — 입자 스크립트는 Particles).
inline constexpr StringView TranslatorParticlesNamespace = "Particles";
// 즉시 상수 이름 첫 마디다(UE CreateRapidIterationConstantName).
inline constexpr StringView TranslatorConstantsNamespace = "Constants";
// 엔진이 배정하는 입자 id 속성이다(UE AcquireID·UniqueID 계수기 — 배정은 합성 PU4e).
inline constexpr StringView TranslatorParticleIdName = "Particles.ID";
inline constexpr StringView TranslatorParticleUniqueIdName = "Particles.UniqueID";
// 남김 mask 이름이다(쓰기가 bool만 받고 커밋이 행을 남길지 정한다).
inline constexpr StringView TranslatorDataInstanceAlive = "DataInstance.Alive";

// text의 첫 마디가 segment와 같은가(대소문자 무시 — PUD67). 같으면 rest는 첫 점 뒤다. 점이 없으면
// false다.
//
// 사용 예:
//   StringView rest;
//   if (TranslatorFirstSegmentIs("Module.Accel", TranslatorModuleNamespace, rest)) { /* "Accel" */
//   }
inline bool TranslatorFirstSegmentIs(StringView text, StringView segment,
                                     StringView& rest) noexcept {
    StringView first;
    return text.Split(TranslatorNameSeparator, first, rest, StringComparison::CaseSensitive) &&
           EqualsIgnoringAsciiCase(first, segment);
}

} // namespace rocks::plume_compiler_detail
