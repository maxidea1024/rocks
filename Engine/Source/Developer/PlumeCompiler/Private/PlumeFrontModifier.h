#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator)의 수식 속성 종류다(Docs/Design/Plume/
// 06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md PU4d2). 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Particles.<수식어>.<원본> 이름의 수식어다(UE IsInitialValue·IsPreviousValue).
enum class FrontModifier : uint8 {
    // 수식 이름이 아니다.
    None,
    // Particles.Initial.X — 생성 끝의 원본 값(엔진이 채운다).
    Initial,
    // Particles.Previous.X — 이 단계 시작의 원본 값(엔진이 채운다).
    Previous
};

} // namespace rocks::plume_compiler_detail
