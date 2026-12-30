#pragma once

#include <Base/Types.h>

// 단계 스크립트 번역기(PlumeScriptTranslator) 내부 자료다. 모듈 밖에 보이지 않는다.
namespace rocks::plume_compiler_detail {

// 연산 낮추기의 꼴이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절 낮추기 표). 각
// 꼴이 쓰는 PlumeOpLowering 칸은 꼴마다 적었다.
enum class PlumeOpForm : uint8 {
    // 왼쪽부터 접기(더한 입력 포함): floatOp / intOp, 논리는 boolOp.
    Fold,
    // 성분마다 op(입력들): floatOp / intOp, 논리는 boolOp, bit는 intOp만.
    Map,
    // 성분마다 op(constant, A): OneMinus·Rcp·Step.
    ConstantLeft,
    // 성분마다 op(mul(constant, A)), floatOp가 없으면 mul(constant, A)만.
    ScaleInput,
    // 성분마다 op(clamp?(A)[, B]), constant가 0이 아니면 mul(constant, 결과).
    Inverse,
    // 성분마다 op(mul(Angle, div(constant(2π), Period))).
    Angle,
    // 성분마다 mul(op(clamp?(A)[, B]), div(Period, constant(2π))).
    InverseAngle,
    // mad(A, B, C) / addi(muli(A, B), C).
    MultiplyAdd,
    // fmod(A, B) / subi(A, muli(B, divi(A, B)))(FMod·FModFast — UE ModuloPrecise·Modulo 정수 판).
    Modulo,
    // float 상수 constant.
    Constant,
    ExecIndex,
    Noise,
    Dot,
    Normalize,
    Length,
    Distance,
    // random / randomi.
    Random,
    // seed 난수 rand3·rand4 — 변형은 index(PlumeSeeded*).
    SeededRandom,
    HashInteger,
    HashFloat,
    // 성분마다 floatOp / intOp 비교, boolOp로 접는다(UE NiagaraAll·NiagaraAny).
    Compare,
    // logic_not(logic_xor(A, B)).
    LogicEqual,
    // static만(A ≠ 0 ? B : C).
    StaticSelect,
    Transpose,
    // 행 번호는 index다.
    Row,
    MatrixMultiply,
    MatrixVector,
    TransformPosition,
    TransformVector,
    Cross
};

} // namespace rocks::plume_compiler_detail
