#pragma once

#include <Base/Types.h>

// Plume VM 연산 열거와 연산 정보 표다(Docs/Design/Plume/07-PlumeVm.ko.md 7.4·7.10·7.12절). 번호는
// UE VectorVM `VVM_OP_XM_LIST`의 기본 연산 98개(`done`부터 `iasf`까지)와 같은 순서다. 합친 연산(UE
// 98번 이후)은 두지 않는다(PUD13).
//
// 사용 예:
//   const PlumeVmOpInfo& info = PlumeVmOpInfoOf(PlumeVmOp::Add);
//   // info.name == "add", info.inputCount == 2, info.outputCount == 1, info.form == Compute

namespace rocks {

enum class PlumeVmOp : uint16 {
    Done,
    Add,
    Sub,
    Mul,
    Div,
    Mad,
    Lerp,
    Rcp,
    Rsq,
    Sqrt,
    Neg,
    Abs,
    Exp,
    Exp2,
    Log,
    Log2,
    Sin,
    Cos,
    Tan,
    Asin,
    Acos,
    Atan,
    Atan2,
    Ceil,
    Floor,
    Fmod,
    Frac,
    Trunc,
    Clamp,
    Min,
    Max,
    Pow,
    Round,
    Sign,
    Step,
    Random,
    Noise,
    CmpLt,
    CmpLe,
    CmpGt,
    CmpGe,
    CmpEq,
    CmpNeq,
    Select,
    AddI,
    SubI,
    MulI,
    DivI,
    ClampI,
    MinI,
    MaxI,
    AbsI,
    NegI,
    SignI,
    RandomI,
    CmpLtI,
    CmpLeI,
    CmpGtI,
    CmpGeI,
    CmpEqI,
    CmpNeqI,
    BitAnd,
    BitOr,
    BitXor,
    BitNot,
    BitLShift,
    BitRShift,
    LogicAnd,
    LogicOr,
    LogicXor,
    LogicNot,
    F2I,
    I2F,
    F2B,
    B2F,
    I2B,
    B2I,
    InputDataFloat,
    InputDataInt32,
    InputDataHalf,
    InputDataNoAdvanceFloat,
    InputDataNoAdvanceInt32,
    InputDataNoAdvanceHalf,
    OutputDataFloat,
    OutputDataInt32,
    OutputDataHalf,
    AcquireIndex,
    ExternalFuncCall,
    ExecIndex,
    Noise2D,
    Noise3D,
    EnterStatScope,
    ExitStatScope,
    UpdateId,
    AcquireId,
    HalfToFloat,
    Fasi,
    Iasf,
    Count
};

// 연산 수다(UE 기본 연산 98개).
inline constexpr uint16 PlumeVmOpCount = static_cast<uint16>(PlumeVmOp::Count);
static_assert(PlumeVmOpCount == 98);

// 명령 꼴이다(7.10절 표). 꼴이 명령의 word 수와 피연산자 뜻을 정한다.
enum class PlumeVmOpForm : uint8 {
    Compute,      // opcode, 입력 inputCount개, 출력 register 1개
    Input,        // opcode, dataSet, component, 출력 register
    Output,       // opcode, dataSet, component, 값
    AcquireIndex, // opcode, dataSet, 남김 mask
    ExecIndex,    // opcode, 출력 register
    External,     // opcode, 외부 index, 피연산자(입력 수 + 출력 수)개
    UpdateId,     // opcode, dataSet, ID 값
    AcquireId,    // opcode, dataSet, ID 출력 register, tag 출력 register
    EnterStat,    // opcode, scope
    ExitStat,     // opcode
    Done          // opcode
};

// 입출력 명령이 다루는 component 형이다.
enum class PlumeVmComponentKind : uint8 {
    Float,
    Int32,
    Half
};

struct PlumeVmOpInfo {
    PlumeVmOp op;
    const char* name;  // UE 이름(소문자, 예: "inputdata_float")
    uint8 inputCount;  // Compute 꼴의 입력 수(다른 꼴은 0)
    uint8 outputCount; // Compute 꼴의 출력 수(1, 다른 꼴은 0)
    PlumeVmOpForm form;
    PlumeVmComponentKind component; // Input·Output 꼴의 component 형(다른 꼴은 Float)
    bool noAdvance;                 // inputdata_noadvance_*
};

// op의 정보다. 범위 밖 값이면 Done의 정보를 돌려준다(검증기는 먼저 범위를 본다).
ROCKS_PLUMEVM_API const PlumeVmOpInfo& PlumeVmOpInfoOf(PlumeVmOp op) noexcept;

// 명령 꼴의 고정 word 수다(opcode 포함). External은 외부 함수 피연산자를 뺀 앞부분(2)이다.
ROCKS_PLUMEVM_API uint32 PlumeVmFixedWordCount(const PlumeVmOpInfo& info) noexcept;

} // namespace rocks
