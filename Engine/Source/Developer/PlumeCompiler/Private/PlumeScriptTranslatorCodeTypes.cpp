#include "PlumeScriptTranslator.h"

#include "PlumeVmIntRules.h"

#include <Base/NumericLimits.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

// Plume 코드 타입·변환·연산이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4 — HLSL 규칙, PUD76).
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView CodeMatrixWord = "float4x4";
// 행렬 한 변의 성분 수다(float4x4).
constexpr uint8 CodeMatrixSize = 4;
// 벡터 성분 수 상한이다.
constexpr uint8 CodeMaxColumns = 4;

struct CodeBaseWord {
    StringView word;
    PlumeIrType base;
};

// half는 float다(IR에 half가 없다 — 6.12.1절).
constexpr CodeBaseWord CodeBaseWords[] = {{"float", PlumeIrType::Float},
                                          {"half", PlumeIrType::Float},
                                          {"int", PlumeIrType::Int},
                                          {"bool", PlumeIrType::Bool}};

enum class CodeOperatorClass : uint8 {
    Arithmetic,
    Bit,
    Compare,
    Logical
};

CodeOperatorClass CodeClassOf(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::BitAnd:
    case PlumeCodeOperator::BitOr:
    case PlumeCodeOperator::BitXor:
    case PlumeCodeOperator::ShiftLeft:
    case PlumeCodeOperator::ShiftRight:
        return CodeOperatorClass::Bit;
    case PlumeCodeOperator::Less:
    case PlumeCodeOperator::LessEqual:
    case PlumeCodeOperator::Greater:
    case PlumeCodeOperator::GreaterEqual:
    case PlumeCodeOperator::Equal:
    case PlumeCodeOperator::NotEqual:
        return CodeOperatorClass::Compare;
    case PlumeCodeOperator::LogicalAnd:
    case PlumeCodeOperator::LogicalOr:
        return CodeOperatorClass::Logical;
    default:
        return CodeOperatorClass::Arithmetic;
    }
}

// 상수 정수 산술·bit 연산을 VM 정수 연산 뜻(PlumeVmIntRules.h)으로 접는다. 접지 않는 연산이면
// false.
bool CodeFoldInt(PlumeCodeOperator operation, int32 left, int32 right, int32& out) noexcept {
    switch (operation) {
    case PlumeCodeOperator::Add:
        out = VmIntAdd(left, right);
        return true;
    case PlumeCodeOperator::Subtract:
        out = VmIntSub(left, right);
        return true;
    case PlumeCodeOperator::Multiply:
        out = VmIntMul(left, right);
        return true;
    case PlumeCodeOperator::Divide:
        out = VmIntDivide(left, right);
        return true;
    case PlumeCodeOperator::Remainder:
        out = VmIntRemainder(left, right);
        return true;
    case PlumeCodeOperator::BitAnd:
        out = left & right;
        return true;
    case PlumeCodeOperator::BitOr:
        out = left | right;
        return true;
    case PlumeCodeOperator::BitXor:
        out = left ^ right;
        return true;
    case PlumeCodeOperator::ShiftLeft:
        out = VmIntShiftLeft(left, right);
        return true;
    case PlumeCodeOperator::ShiftRight:
        out = VmIntShiftRight(left, right);
        return true;
    default:
        return false;
    }
}

PlumeVmOp CodeFloatOp(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::Subtract:
        return PlumeVmOp::Sub;
    case PlumeCodeOperator::Multiply:
        return PlumeVmOp::Mul;
    case PlumeCodeOperator::Divide:
        return PlumeVmOp::Div;
    case PlumeCodeOperator::Remainder:
        return PlumeVmOp::Fmod;
    case PlumeCodeOperator::Less:
        return PlumeVmOp::CmpLt;
    case PlumeCodeOperator::LessEqual:
        return PlumeVmOp::CmpLe;
    case PlumeCodeOperator::Greater:
        return PlumeVmOp::CmpGt;
    case PlumeCodeOperator::GreaterEqual:
        return PlumeVmOp::CmpGe;
    case PlumeCodeOperator::Equal:
        return PlumeVmOp::CmpEq;
    case PlumeCodeOperator::NotEqual:
        return PlumeVmOp::CmpNeq;
    default:
        return PlumeVmOp::Add;
    }
}

PlumeVmOp CodeIntOp(PlumeCodeOperator operation) noexcept {
    switch (operation) {
    case PlumeCodeOperator::Subtract:
        return PlumeVmOp::SubI;
    case PlumeCodeOperator::Multiply:
        return PlumeVmOp::MulI;
    case PlumeCodeOperator::Divide:
        return PlumeVmOp::DivI;
    case PlumeCodeOperator::Less:
        return PlumeVmOp::CmpLtI;
    case PlumeCodeOperator::LessEqual:
        return PlumeVmOp::CmpLeI;
    case PlumeCodeOperator::Greater:
        return PlumeVmOp::CmpGtI;
    case PlumeCodeOperator::GreaterEqual:
        return PlumeVmOp::CmpGeI;
    case PlumeCodeOperator::Equal:
        return PlumeVmOp::CmpEqI;
    case PlumeCodeOperator::NotEqual:
        return PlumeVmOp::CmpNeqI;
    case PlumeCodeOperator::BitAnd:
        return PlumeVmOp::BitAnd;
    case PlumeCodeOperator::BitOr:
        return PlumeVmOp::BitOr;
    case PlumeCodeOperator::BitXor:
        return PlumeVmOp::BitXor;
    case PlumeCodeOperator::ShiftLeft:
        return PlumeVmOp::BitLShift;
    case PlumeCodeOperator::ShiftRight:
        return PlumeVmOp::BitRShift;
    default:
        return PlumeVmOp::AddI;
    }
}

} // namespace

FrontCodeType PlumeScriptTranslator::CodeTypeOfWord(StringView word) noexcept {
    if (word == CodeMatrixWord) {
        return FrontCodeType{PlumeIrType::Float, CodeMatrixSize, CodeMatrixSize};
    }

    for (const CodeBaseWord& entry : CodeBaseWords) {
        if (!word.StartsWith(entry.word, StringComparison::CaseSensitive)) {
            continue;
        }

        const StringView rest =
            word.SliceBytes(entry.word.ByteCount(), word.ByteCount() - entry.word.ByteCount());
        if (rest.IsEmpty()) {
            return FrontCodeType{entry.base, 1, 1};
        }

        if (rest.ByteCount() == 1 && rest.Data()[0] >= '2' &&
            rest.Data()[0] <= '0' + CodeMaxColumns) {
            return FrontCodeType{entry.base, static_cast<uint8>(rest.Data()[0] - '0'), 1};
        }
    }

    return FrontCodeType{};
}

FrontCodeType PlumeScriptTranslator::CodeTypeOfPin(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Float || type == PlumeTypes::Half) {
        return FrontCodeType{PlumeIrType::Float, 1, 1};
    }

    if (type == PlumeTypes::Vec2 || type == PlumeTypes::HalfVec2) {
        return FrontCodeType{PlumeIrType::Float, 2, 1};
    }

    if (type == PlumeTypes::Vec3 || type == PlumeTypes::HalfVec3 || type == PlumeTypes::Position) {
        return FrontCodeType{PlumeIrType::Float, 3, 1};
    }

    if (type == PlumeTypes::Vec4 || type == PlumeTypes::HalfVec4 || type == PlumeTypes::Color ||
        type == PlumeTypes::Quat) {
        return FrontCodeType{PlumeIrType::Float, CodeMaxColumns, 1};
    }

    if (type == PlumeTypes::Matrix) {
        return FrontCodeType{PlumeIrType::Float, CodeMatrixSize, CodeMatrixSize};
    }

    if (type == PlumeTypes::Bool) {
        return FrontCodeType{PlumeIrType::Bool, 1, 1};
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (type == PlumeTypes::Int ||
        (layout != nullptr && layout->typeClass == PlumeTypeClass::Enum)) {
        return FrontCodeType{PlumeIrType::Int, 1, 1};
    }

    return FrontCodeType{};
}

FrontCodeValue PlumeScriptTranslator::CodeMake(FrontCodeType type,
                                               Span<const PlumeIrValue> components) noexcept {
    FrontCodeValue value;
    value.first = static_cast<uint32>(components_.Size());
    if (!components_.TryAppend(components)) {
        outOfMemory_ = true;
        return FrontCodeValue{};
    }

    value.type = type;
    return value;
}

FrontCodeValue PlumeScriptTranslator::CodeConstantInt(int32 constant) noexcept {
    const PlumeIrValue components[] = {builder_.ConstantInt(constant)};
    FrontCodeValue value = CodeMake(FrontCodeType{PlumeIrType::Int, 1, 1}, components);
    value.constant = !value.IsError();
    value.constantValue = constant;
    return value;
}

FrontCodeValue PlumeScriptTranslator::CodeZero(FrontCodeType type) noexcept {
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < type.Count(); ++index) {
        components[index] = ConstantOf(type.base, 0);
    }

    return CodeMake(type, Span<const PlumeIrValue>(components, type.Count()));
}

PlumeIrValue PlumeScriptTranslator::CodeComponent(const FrontCodeValue& value,
                                                  uint32 index) const noexcept {
    return components_[value.first + index];
}

PlumeIrValue PlumeScriptTranslator::CodeConvertBase(PlumeIrValue value, PlumeIrType to) noexcept {
    const PlumeIrType from = builder_.TypeOf(value);
    if (from == to) {
        return value;
    }

    // bool로는 HLSL 뜻(0이 아니면 참 — 음수도 참)이다. VM f2b·i2b(a > 0)는 쓰지 않는다(PUD76).
    if (to == PlumeIrType::Bool) {
        if (from == PlumeIrType::Float) {
            const PlumeIrValue operands[] = {value, builder_.ConstantFloat(0.0f)};
            return builder_.Compute(PlumeVmOp::CmpNeq, operands);
        }

        const PlumeIrValue operands[] = {value, builder_.ConstantInt(0)};
        return builder_.Compute(PlumeVmOp::CmpNeqI, operands);
    }

    return ConvertComponent(value, to);
}

FrontCodeValue PlumeScriptTranslator::CodeConvert(FrontCodeContext& context,
                                                  const FrontCodeValue& value, FrontCodeType type,
                                                  const PlumeCodeNode& at, bool cast) noexcept {
    if (value.IsError() || !type.IsValid()) {
        return FrontCodeValue{};
    }

    const FrontCodeType from = value.type;
    if (from == type) {
        return value;
    }

    // 모양: 스칼라는 퍼진다. 행렬은 행렬끼리만이다. 큰 벡터는 앞 성분으로 줄인다(암시 변환은
    // Warning — HLSL X3206). 작은 벡터는 키울 수 없다.
    const bool splat = from.IsScalar();
    if (!splat && (type.IsMatrix() != from.IsMatrix() || from.columns < type.columns)) {
        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
        return FrontCodeValue{};
    }

    if (!splat && from.columns > type.columns && !cast) {
        CodeReport(context, PlumeCompileMessageCode::CodeImplicitTruncation, at);
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < type.Count(); ++index) {
        components[index] = CodeConvertBase(CodeComponent(value, splat ? 0 : index), type.base);
    }

    FrontCodeValue result = CodeMake(type, Span<const PlumeIrValue>(components, type.Count()));
    return result;
}

FrontCodeType PlumeScriptTranslator::CodeShape(FrontCodeContext& context, const PlumeCodeNode& at,
                                               FrontCodeType left, FrontCodeType right) noexcept {
    if (left.IsMatrix() || right.IsMatrix()) {
        // 행렬은 같은 행렬·스칼라와만 성분 연산한다.
        if ((left.IsMatrix() || left.IsScalar()) && (right.IsMatrix() || right.IsScalar())) {
            return FrontCodeType{PlumeIrType::Float, CodeMatrixSize, CodeMatrixSize};
        }

        CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
        return FrontCodeType{};
    }

    if (left.IsScalar()) {
        return right;
    }

    if (right.IsScalar()) {
        return left;
    }

    if (left.columns != right.columns) {
        CodeReport(context, PlumeCompileMessageCode::CodeImplicitTruncation, at);
    }

    return left.columns < right.columns ? left : right;
}

FrontCodeValue PlumeScriptTranslator::CodeFit(const FrontCodeValue& value, FrontCodeType shape,
                                              PlumeIrType base) noexcept {
    const bool splat = value.type.IsScalar();
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < shape.Count(); ++index) {
        components[index] = CodeConvertBase(CodeComponent(value, splat ? 0 : index), base);
    }

    return CodeMake(FrontCodeType{base, shape.columns, shape.rows},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

PlumeIrValue PlumeScriptTranslator::CodeOperate(PlumeCodeOperator operation, PlumeIrType base,
                                                PlumeIrValue left, PlumeIrValue right) noexcept {
    if (base == PlumeIrType::Bool) {
        const PlumeIrValue operands[] = {left, right};
        return builder_.Compute(operation == PlumeCodeOperator::LogicalAnd ? PlumeVmOp::LogicAnd
                                                                           : PlumeVmOp::LogicOr,
                                operands);
    }

    if (base == PlumeIrType::Float) {
        const PlumeIrValue operands[] = {left, right};
        return builder_.Compute(CodeFloatOp(operation), operands);
    }

    if (operation == PlumeCodeOperator::Remainder) {
        // VM에 정수 나머지가 없다: subi(a, muli(b, divi(a, b))) — 0 쪽 버림(6.12.5절 FMod).
        const PlumeIrValue divide[] = {left, right};
        const PlumeIrValue quotient = builder_.Compute(PlumeVmOp::DivI, divide);
        const PlumeIrValue multiply[] = {right, quotient};
        const PlumeIrValue product = builder_.Compute(PlumeVmOp::MulI, multiply);
        const PlumeIrValue subtract[] = {left, product};
        return builder_.Compute(PlumeVmOp::SubI, subtract);
    }

    const PlumeIrValue operands[] = {left, right};
    return builder_.Compute(CodeIntOp(operation), operands);
}

FrontCodeValue PlumeScriptTranslator::CodeBinary(FrontCodeContext& context, const PlumeCodeNode& at,
                                                 PlumeCodeOperator operation,
                                                 const FrontCodeValue& left,
                                                 const FrontCodeValue& right) noexcept {
    if (left.IsError() || right.IsError()) {
        return FrontCodeValue{};
    }

    const CodeOperatorClass kind = CodeClassOf(operation);
    const bool anyFloat =
        left.type.base == PlumeIrType::Float || right.type.base == PlumeIrType::Float;
    // 피연산자 형: 산술·비교는 float이 int를 이기고 bool은 int로 오른다(C 승격). bit는 int만,
    // 논리는 bool이다.
    PlumeIrType base = anyFloat ? PlumeIrType::Float : PlumeIrType::Int;
    if (kind == CodeOperatorClass::Bit) {
        if (anyFloat) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
            return FrontCodeValue{};
        }

        base = PlumeIrType::Int;
    } else if (kind == CodeOperatorClass::Logical) {
        base = PlumeIrType::Bool;
    }

    if ((kind == CodeOperatorClass::Arithmetic || kind == CodeOperatorClass::Bit) &&
        base == PlumeIrType::Int && left.constant && right.constant) {
        int32 folded = 0;
        if (CodeFoldInt(operation, left.constantValue, right.constantValue, folded)) {
            return CodeConstantInt(folded);
        }
    }

    const FrontCodeType shape = CodeShape(context, at, left.type, right.type);
    if (!shape.IsValid()) {
        return FrontCodeValue{};
    }

    const FrontCodeValue leftFit = CodeFit(left, shape, base);
    const FrontCodeValue rightFit = CodeFit(right, shape, base);
    if (leftFit.IsError() || rightFit.IsError()) {
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < shape.Count(); ++index) {
        components[index] = CodeOperate(operation, base, CodeComponent(leftFit, index),
                                        CodeComponent(rightFit, index));
    }

    const bool boolResult =
        kind == CodeOperatorClass::Compare || kind == CodeOperatorClass::Logical;
    return CodeMake(FrontCodeType{boolResult ? PlumeIrType::Bool : base, shape.columns, shape.rows},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

FrontCodeValue PlumeScriptTranslator::CodeUnary(FrontCodeContext& context, const PlumeCodeNode& at,
                                                const FrontCodeValue& value) noexcept {
    if (value.IsError()) {
        return FrontCodeValue{};
    }

    const PlumeIrType from = value.type.base;
    PlumeIrType base = from == PlumeIrType::Bool ? PlumeIrType::Int : from;
    PlumeVmOp op = PlumeVmOp::Neg;
    switch (at.operation) {
    case PlumeCodeOperator::Negate:
        if (value.constant) {
            return CodeConstantInt(VmIntSub(0, value.constantValue));
        }

        op = base == PlumeIrType::Float ? PlumeVmOp::Neg : PlumeVmOp::NegI;
        break;
    case PlumeCodeOperator::Plus:
        return from == PlumeIrType::Bool ? CodeFit(value, value.type, PlumeIrType::Int) : value;
    case PlumeCodeOperator::LogicalNot:
        base = PlumeIrType::Bool;
        op = PlumeVmOp::LogicNot;
        break;
    case PlumeCodeOperator::BitNot:
        if (from == PlumeIrType::Float) {
            CodeReport(context, PlumeCompileMessageCode::CodeTypeMismatch, at);
            return FrontCodeValue{};
        }

        if (value.constant) {
            return CodeConstantInt(~value.constantValue);
        }

        op = PlumeVmOp::BitNot;
        break;
    default:
        CodeReport(context, PlumeCompileMessageCode::InternalError, at);
        return FrontCodeValue{};
    }

    const FrontCodeValue fit = CodeFit(value, value.type, base);
    if (fit.IsError()) {
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < value.type.Count(); ++index) {
        const PlumeIrValue operands[] = {CodeComponent(fit, index)};
        components[index] = builder_.Compute(op, operands);
    }

    return CodeMake(fit.type, Span<const PlumeIrValue>(components, value.type.Count()));
}

FrontCodeValue PlumeScriptTranslator::CodeConditional(FrontCodeContext& context,
                                                      const PlumeCodeNode& at,
                                                      const FrontCodeValue& condition,
                                                      const FrontCodeValue& whenTrue,
                                                      const FrontCodeValue& whenFalse) noexcept {
    if (condition.IsError() || whenTrue.IsError() || whenFalse.IsError()) {
        return FrontCodeValue{};
    }

    // 두 쪽을 모두 계산하고 성분마다 고른다(HLSL 벡터 삼항과 같다).
    PlumeIrType base = PlumeIrType::Bool;
    if (whenTrue.type.base == PlumeIrType::Float || whenFalse.type.base == PlumeIrType::Float) {
        base = PlumeIrType::Float;
    } else if (whenTrue.type.base == PlumeIrType::Int || whenFalse.type.base == PlumeIrType::Int) {
        base = PlumeIrType::Int;
    }

    FrontCodeType shape = CodeShape(context, at, whenTrue.type, whenFalse.type);
    if (shape.IsValid() && !condition.type.IsScalar()) {
        shape = CodeShape(context, at, shape, condition.type);
    }

    if (!shape.IsValid()) {
        return FrontCodeValue{};
    }

    const FrontCodeValue mask = CodeFit(condition, shape, PlumeIrType::Bool);
    const FrontCodeValue first = CodeFit(whenTrue, shape, base);
    const FrontCodeValue second = CodeFit(whenFalse, shape, base);
    if (mask.IsError() || first.IsError() || second.IsError()) {
        return FrontCodeValue{};
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < shape.Count(); ++index) {
        const PlumeIrValue operands[] = {CodeComponent(mask, index), CodeComponent(first, index),
                                         CodeComponent(second, index)};
        components[index] = builder_.Compute(PlumeVmOp::Select, operands);
    }

    return CodeMake(FrontCodeType{base, shape.columns, shape.rows},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

} // namespace rocks::plume_compiler_detail
