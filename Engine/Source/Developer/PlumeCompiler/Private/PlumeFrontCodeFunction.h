#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 내장 함수 인자 수 상한이다(clamp·lerp·mad·smoothstep).
inline constexpr usize FrontCodeMaxArguments = 3;

// Plume 코드 내장 함수 무리다(6.12.9절 PU4d4b1 — 인자 성분 형·결과·낮추기를 정한다).
enum class FrontCodeFunction : uint8 {
    // 실수 성분 함수: int·bool 인자는 float, 결과 float(연산 표 줄을 성분마다).
    Real,
    // 수치 성분 함수: bool은 int, 모두 int면 int, 아니면 float(연산 표 줄을 성분마다).
    Numeric,
    Dot,
    Length,
    Normalize,
    Distance,
    Cross,
    Reflect,
    Saturate,
    Smoothstep,
    Step,
    Sign,
    AsInt,
    AsFloat,
    Any,
    All,
    IsNan,
    IsInf,
    IsFinite,
    Mul,
    Transpose
};

} // namespace rocks::plume_compiler_detail
