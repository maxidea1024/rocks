#include <PlumeVm/PlumeVmOpcode.h>

// 연산 정보 표다(Docs/Design/Plume/07-PlumeVm.ko.md 7.10절). 순서는 PlumeVmOp 열거와 같고 시험이
// 확인한다. 입력 수는 UE `VVM_OP_XM_LIST`의 입력 칸과 같다.

namespace rocks {

namespace {

using Form = PlumeVmOpForm;
using Kind = PlumeVmComponentKind;

constexpr PlumeVmOpInfo Compute(PlumeVmOp op, const char* name, uint8 inputs) noexcept {
    return {op, name, inputs, 1, Form::Compute, Kind::Float, false};
}

constexpr PlumeVmOpInfo Other(PlumeVmOp op, const char* name, Form form) noexcept {
    return {op, name, 0, 0, form, Kind::Float, false};
}

constexpr PlumeVmOpInfo Data(PlumeVmOp op, const char* name, Form form, Kind kind,
                             bool noAdvance) noexcept {
    return {op, name, 0, 0, form, kind, noAdvance};
}

constexpr PlumeVmOpInfo OpTable[] = {
    Other(PlumeVmOp::Done, "done", Form::Done),
    Compute(PlumeVmOp::Add, "add", 2),
    Compute(PlumeVmOp::Sub, "sub", 2),
    Compute(PlumeVmOp::Mul, "mul", 2),
    Compute(PlumeVmOp::Div, "div", 2),
    Compute(PlumeVmOp::Mad, "mad", 3),
    Compute(PlumeVmOp::Lerp, "lerp", 3),
    Compute(PlumeVmOp::Rcp, "rcp", 1),
    Compute(PlumeVmOp::Rsq, "rsq", 1),
    Compute(PlumeVmOp::Sqrt, "sqrt", 1),
    Compute(PlumeVmOp::Neg, "neg", 1),
    Compute(PlumeVmOp::Abs, "abs", 1),
    Compute(PlumeVmOp::Exp, "exp", 1),
    Compute(PlumeVmOp::Exp2, "exp2", 1),
    Compute(PlumeVmOp::Log, "log", 1),
    Compute(PlumeVmOp::Log2, "log2", 1),
    Compute(PlumeVmOp::Sin, "sin", 1),
    Compute(PlumeVmOp::Cos, "cos", 1),
    Compute(PlumeVmOp::Tan, "tan", 1),
    Compute(PlumeVmOp::Asin, "asin", 1),
    Compute(PlumeVmOp::Acos, "acos", 1),
    Compute(PlumeVmOp::Atan, "atan", 1),
    Compute(PlumeVmOp::Atan2, "atan2", 2),
    Compute(PlumeVmOp::Ceil, "ceil", 1),
    Compute(PlumeVmOp::Floor, "floor", 1),
    Compute(PlumeVmOp::Fmod, "fmod", 2),
    Compute(PlumeVmOp::Frac, "frac", 1),
    Compute(PlumeVmOp::Trunc, "trunc", 1),
    Compute(PlumeVmOp::Clamp, "clamp", 3),
    Compute(PlumeVmOp::Min, "min", 2),
    Compute(PlumeVmOp::Max, "max", 2),
    Compute(PlumeVmOp::Pow, "pow", 2),
    Compute(PlumeVmOp::Round, "round", 1),
    Compute(PlumeVmOp::Sign, "sign", 1),
    Compute(PlumeVmOp::Step, "step", 2),
    Compute(PlumeVmOp::Random, "random", 1),
    Compute(PlumeVmOp::Noise, "noise", 1),
    Compute(PlumeVmOp::CmpLt, "cmplt", 2),
    Compute(PlumeVmOp::CmpLe, "cmple", 2),
    Compute(PlumeVmOp::CmpGt, "cmpgt", 2),
    Compute(PlumeVmOp::CmpGe, "cmpge", 2),
    Compute(PlumeVmOp::CmpEq, "cmpeq", 2),
    Compute(PlumeVmOp::CmpNeq, "cmpneq", 2),
    Compute(PlumeVmOp::Select, "select", 3),
    Compute(PlumeVmOp::AddI, "addi", 2),
    Compute(PlumeVmOp::SubI, "subi", 2),
    Compute(PlumeVmOp::MulI, "muli", 2),
    Compute(PlumeVmOp::DivI, "divi", 2),
    Compute(PlumeVmOp::ClampI, "clampi", 3),
    Compute(PlumeVmOp::MinI, "mini", 2),
    Compute(PlumeVmOp::MaxI, "maxi", 2),
    Compute(PlumeVmOp::AbsI, "absi", 1),
    Compute(PlumeVmOp::NegI, "negi", 1),
    Compute(PlumeVmOp::SignI, "signi", 1),
    Compute(PlumeVmOp::RandomI, "randomi", 1),
    Compute(PlumeVmOp::CmpLtI, "cmplti", 2),
    Compute(PlumeVmOp::CmpLeI, "cmplei", 2),
    Compute(PlumeVmOp::CmpGtI, "cmpgti", 2),
    Compute(PlumeVmOp::CmpGeI, "cmpgei", 2),
    Compute(PlumeVmOp::CmpEqI, "cmpeqi", 2),
    Compute(PlumeVmOp::CmpNeqI, "cmpneqi", 2),
    Compute(PlumeVmOp::BitAnd, "bit_and", 2),
    Compute(PlumeVmOp::BitOr, "bit_or", 2),
    Compute(PlumeVmOp::BitXor, "bit_xor", 2),
    Compute(PlumeVmOp::BitNot, "bit_not", 1),
    Compute(PlumeVmOp::BitLShift, "bit_lshift", 2),
    Compute(PlumeVmOp::BitRShift, "bit_rshift", 2),
    Compute(PlumeVmOp::LogicAnd, "logic_and", 2),
    Compute(PlumeVmOp::LogicOr, "logic_or", 2),
    Compute(PlumeVmOp::LogicXor, "logic_xor", 2),
    Compute(PlumeVmOp::LogicNot, "logic_not", 1),
    Compute(PlumeVmOp::F2I, "f2i", 1),
    Compute(PlumeVmOp::I2F, "i2f", 1),
    Compute(PlumeVmOp::F2B, "f2b", 1),
    Compute(PlumeVmOp::B2F, "b2f", 1),
    Compute(PlumeVmOp::I2B, "i2b", 1),
    Compute(PlumeVmOp::B2I, "b2i", 1),
    Data(PlumeVmOp::InputDataFloat, "inputdata_float", Form::Input, Kind::Float, false),
    Data(PlumeVmOp::InputDataInt32, "inputdata_int32", Form::Input, Kind::Int32, false),
    Data(PlumeVmOp::InputDataHalf, "inputdata_half", Form::Input, Kind::Half, false),
    Data(PlumeVmOp::InputDataNoAdvanceFloat, "inputdata_noadvance_float", Form::Input, Kind::Float,
         true),
    Data(PlumeVmOp::InputDataNoAdvanceInt32, "inputdata_noadvance_int32", Form::Input, Kind::Int32,
         true),
    Data(PlumeVmOp::InputDataNoAdvanceHalf, "inputdata_noadvance_half", Form::Input, Kind::Half,
         true),
    Data(PlumeVmOp::OutputDataFloat, "outputdata_float", Form::Output, Kind::Float, false),
    Data(PlumeVmOp::OutputDataInt32, "outputdata_int32", Form::Output, Kind::Int32, false),
    Data(PlumeVmOp::OutputDataHalf, "outputdata_half", Form::Output, Kind::Half, false),
    Other(PlumeVmOp::AcquireIndex, "acquireindex", Form::AcquireIndex),
    Other(PlumeVmOp::ExternalFuncCall, "external_func_call", Form::External),
    Other(PlumeVmOp::ExecIndex, "exec_index", Form::ExecIndex),
    Compute(PlumeVmOp::Noise2D, "noise2D", 2),
    Compute(PlumeVmOp::Noise3D, "noise3D", 3),
    Other(PlumeVmOp::EnterStatScope, "enter_stat_scope", Form::EnterStat),
    Other(PlumeVmOp::ExitStatScope, "exit_stat_scope", Form::ExitStat),
    Other(PlumeVmOp::UpdateId, "update_id", Form::UpdateId),
    Other(PlumeVmOp::AcquireId, "acquire_id", Form::AcquireId),
    Compute(PlumeVmOp::HalfToFloat, "half_to_float", 1),
    Compute(PlumeVmOp::Fasi, "fasi", 1),
    Compute(PlumeVmOp::Iasf, "iasf", 1),
};

static_assert(sizeof(OpTable) / sizeof(OpTable[0]) == PlumeVmOpCount);

} // namespace

const PlumeVmOpInfo& PlumeVmOpInfoOf(PlumeVmOp op) noexcept {
    const uint16 index = static_cast<uint16>(op);
    return index < PlumeVmOpCount ? OpTable[index] : OpTable[0];
}

uint32 PlumeVmFixedWordCount(const PlumeVmOpInfo& info) noexcept {
    switch (info.form) {
    case PlumeVmOpForm::Compute:
        return 1u + info.inputCount + info.outputCount;
    case PlumeVmOpForm::Input:
    case PlumeVmOpForm::Output:
        return 4;
    case PlumeVmOpForm::AcquireIndex:
    case PlumeVmOpForm::UpdateId:
        return 3;
    case PlumeVmOpForm::ExecIndex:
    case PlumeVmOpForm::External:
    case PlumeVmOpForm::EnterStat:
        return 2;
    case PlumeVmOpForm::AcquireId:
        return 4;
    case PlumeVmOpForm::ExitStat:
    case PlumeVmOpForm::Done:
        return 1;
    }
    return 1;
}

} // namespace rocks
