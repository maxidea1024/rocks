#pragma once

#include <Core/Text/StringView.h>

// 이미터 이름 규칙과 예약 이름공간이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e1 — PUD89, PU4e3 구현 결정). 단계 컴파일·시스템 합성
// (PlumeCompiler)과 컴파일 결과 읽기(ReadPlumeCompiledSystemData)가 같은 검사를 쓴다.
//
// 사용 예:
//   if (!PlumeIsValidEmitterName("Sparks")) { ... }  // 참이면 통과
//   PlumeIsValidEmitterName("Emitter");              // 거짓 — 예약 이름공간
namespace rocks {

// 호출 이름·이미터 이름으로 쓸 수 없는 첫 마디다(5.2절 예약 이름공간 — 별칭 뒤 Module.X나
// Emitter.X가 외부 상수·속성·지역 이름이 되지 않게). 비교는 대소문자 무시다.
inline constexpr StringView PlumeReservedNamespaces[] = {
    "Engine", "User",         "System",           "Emitter",        "Particles", "Module",
    "Local",  "Output",       "Transient",        "StackContext",   "Constants", "NPC",
    "Array",  "DataInstance", "ScriptPersistent", "ScriptTransient"};

// 이미터 이름이 식별자 꼴(첫 글자 ASCII 영문자·_, 나머지 영문자·숫자·_)이고 예약 이름공간 첫
// 마디(대소문자 무시)가 아닌가. 빈 이름은 거짓이다.
ROCKS_PLUME_API bool PlumeIsValidEmitterName(StringView name) noexcept;

} // namespace rocks
