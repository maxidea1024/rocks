#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 컴파일 상수가 읽는 이미터 표지다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md 컴파일 상수 — UE define Emitter.Localspace·Determinism·
// InterpolatedSpawn).
enum class FrontEmitterFlag : uint8 {
    LocalSpace,
    Determinism,
    InterpolatedSpawn,
};

} // namespace rocks::plume_compiler_detail
