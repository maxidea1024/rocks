#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// Plume 코드 내장 함수 인자 수 상한이다(hash·hash_float의 더한 인자 — 6.12.9절 PU4d4b2).
inline constexpr usize FrontCodeMaxArguments = 8;

// Plume 코드 내장 함수 무리다(6.12.9절 PU4d4b1·PU4d4b2 — 인자 성분 형·결과·낮추기를 정한다).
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
    Transpose,
    // seed 없는 난수 rand(x)(int 스칼라 x는 randomi, 그 밖은 실수 성분마다 random).
    Random,
    // seed 없는 실수 난수 rand_float(x).
    RandomFloat,
    // seed 없는 정수 난수 rand_int(x)(int 스칼라만).
    RandomInt,
    // seed 난수 rand(x, s1, s2, s3)·rand_float·rand_int(그래프 SeededRand 셋).
    SeededRandom,
    SeededRandomFloat,
    SeededRandomInt,
    // 해시 hash(a, b, …)·hash_float(a, b, …)(그래프 Hash Integer·Hash Float).
    Hash,
    HashFloat,
    // 시뮬레이션 단계 반복 정보 SimulationStage_Get*()(인자 없음 — UE
    // NiagaraEmitterInstanceShader.usf:573–585, 08.32.6절). 줄의 op 칸이 고르는 값이다.
    SimulationStage
};

} // namespace rocks::plume_compiler_detail
