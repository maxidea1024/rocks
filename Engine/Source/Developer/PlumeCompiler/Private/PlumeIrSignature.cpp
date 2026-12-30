#include <PlumeCompiler/PlumeIrSignature.h>

namespace rocks {

namespace {

PlumeIrSignature IrUniformSignature(uint8 inputCount, PlumeIrType input,
                                    PlumeIrType result) noexcept {
    PlumeIrSignature signature;
    signature.inputCount = inputCount;
    for (uint8 index = 0; index < inputCount; ++index) {
        signature.inputs[index] = input;
    }

    signature.result = result;
    return signature;
}

} // namespace

bool PlumeIrComputeSignature(PlumeVmOp op, PlumeIrSignature& out) noexcept {
    const PlumeVmOpInfo& info = PlumeVmOpInfoOf(op);
    if (info.form != PlumeVmOpForm::Compute) {
        return false;
    }

    const uint8 count = info.inputCount;
    switch (op) {
    case PlumeVmOp::CmpLt:
    case PlumeVmOp::CmpLe:
    case PlumeVmOp::CmpGt:
    case PlumeVmOp::CmpGe:
    case PlumeVmOp::CmpEq:
    case PlumeVmOp::CmpNeq:
    case PlumeVmOp::F2B:
        out = IrUniformSignature(count, PlumeIrType::Float, PlumeIrType::Bool);
        return true;
    case PlumeVmOp::Select: {
        PlumeIrSignature signature;
        signature.inputCount = 3;
        signature.inputs[0] = PlumeIrType::Bool;
        signature.generic = true;
        out = signature;
        return true;
    }
    case PlumeVmOp::AddI:
    case PlumeVmOp::SubI:
    case PlumeVmOp::MulI:
    case PlumeVmOp::DivI:
    case PlumeVmOp::ClampI:
    case PlumeVmOp::MinI:
    case PlumeVmOp::MaxI:
    case PlumeVmOp::AbsI:
    case PlumeVmOp::NegI:
    case PlumeVmOp::SignI:
    case PlumeVmOp::RandomI:
    case PlumeVmOp::BitAnd:
    case PlumeVmOp::BitOr:
    case PlumeVmOp::BitXor:
    case PlumeVmOp::BitNot:
    case PlumeVmOp::BitLShift:
    case PlumeVmOp::BitRShift:
        out = IrUniformSignature(count, PlumeIrType::Int, PlumeIrType::Int);
        return true;
    case PlumeVmOp::CmpLtI:
    case PlumeVmOp::CmpLeI:
    case PlumeVmOp::CmpGtI:
    case PlumeVmOp::CmpGeI:
    case PlumeVmOp::CmpEqI:
    case PlumeVmOp::CmpNeqI:
    case PlumeVmOp::I2B:
        out = IrUniformSignature(count, PlumeIrType::Int, PlumeIrType::Bool);
        return true;
    case PlumeVmOp::LogicAnd:
    case PlumeVmOp::LogicOr:
    case PlumeVmOp::LogicXor:
    case PlumeVmOp::LogicNot:
        out = IrUniformSignature(count, PlumeIrType::Bool, PlumeIrType::Bool);
        return true;
    case PlumeVmOp::F2I:
    case PlumeVmOp::Fasi:
        out = IrUniformSignature(count, PlumeIrType::Float, PlumeIrType::Int);
        return true;
    case PlumeVmOp::I2F:
    case PlumeVmOp::Iasf:
    case PlumeVmOp::HalfToFloat:
        out = IrUniformSignature(count, PlumeIrType::Int, PlumeIrType::Float);
        return true;
    case PlumeVmOp::B2F:
        out = IrUniformSignature(count, PlumeIrType::Bool, PlumeIrType::Float);
        return true;
    case PlumeVmOp::B2I:
        out = IrUniformSignature(count, PlumeIrType::Bool, PlumeIrType::Int);
        return true;
    default:
        // 나머지 계산 연산(float 산술·초월·반올림·random·noise)은 Float → Float다.
        out = IrUniformSignature(count, PlumeIrType::Float, PlumeIrType::Float);
        return true;
    }
}

} // namespace rocks
