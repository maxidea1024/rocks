#pragma once

#include <Core/Containers/Span.h>
#include <Plume/PlumeNumericOutputTypeSelection.h>
#include <Plume/PlumeTypeId.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 함수다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 수치 출력 타입이다(UE FNiagaraTypeDefinition::GetNumericOutputType — 6.12.5절 공통 순서 4).
// Largest·Smallest는 UE OrderedNumericTypes 순서의 끝·앞, Scalar는 float 계열·int·bool 순이다.
// None·Custom·빈 목록·genericNumeric이 섞인 목록은 genericNumeric(정하지 못함)이다.
PlumeTypeId PlumeNumericOutputType(Span<const PlumeTypeId> types,
                                   PlumeNumericOutputTypeSelection mode) noexcept;

// float 계열 타입인지다(UE IsFloatPrimitive — float·vec2·vec3·vec4·matrix·color·quat·position).
bool PlumeIsFloatPrimitive(PlumeTypeId type) noexcept;

} // namespace rocks::plume_compiler_detail
