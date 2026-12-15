#include "PlumeScriptTranslator.h"

#include "PlumeOpLowering.h"

// Plume 코드 내장 함수 호출이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.9-OptimizeAndCode.ko.md PU4d4b1 — 내장 함수 표). 연산 표 줄은 그래프 Op 노드의
// 낮추기(LowerOpForm)를 그대로 불러 같은 VM 값을 낸다.
namespace rocks::plume_compiler_detail {

namespace {

struct CodeFunctionEntry {
    StringView name;
    FrontCodeFunction kind;
    uint8 arguments;
    // 연산 표 줄 이름이다(연산 표를 부르지 않는 함수는 빈 값).
    StringView op;
};

constexpr CodeFunctionEntry CodeFunctionTable[] = {
    {"abs", FrontCodeFunction::Numeric, 1, "Numeric::Abs"},
    {"ceil", FrontCodeFunction::Real, 1, "Numeric::Ceil"},
    {"floor", FrontCodeFunction::Real, 1, "Numeric::Floor"},
    {"frac", FrontCodeFunction::Real, 1, "Numeric::Frac"},
    {"round", FrontCodeFunction::Real, 1, "Numeric::Round"},
    {"trunc", FrontCodeFunction::Real, 1, "Numeric::Trunc"},
    {"sqrt", FrontCodeFunction::Real, 1, "Numeric::Sqrt"},
    {"rsqrt", FrontCodeFunction::Real, 1, "Numeric::RSqrt"},
    {"exp", FrontCodeFunction::Real, 1, "Numeric::Exp"},
    {"exp2", FrontCodeFunction::Real, 1, "Numeric::Exp2"},
    {"log", FrontCodeFunction::Real, 1, "Numeric::Log"},
    {"log2", FrontCodeFunction::Real, 1, "Numeric::Log2"},
    {"rcp", FrontCodeFunction::Real, 1, "Numeric::Rcp"},
    {"sin", FrontCodeFunction::Real, 1, "Numeric::Sine(Radians)"},
    {"cos", FrontCodeFunction::Real, 1, "Numeric::Cosine(Radians)"},
    {"tan", FrontCodeFunction::Real, 1, "Numeric::Tangent(Radians)"},
    {"asin", FrontCodeFunction::Real, 1, "Numeric::ArcSine(Radians)"},
    {"acos", FrontCodeFunction::Real, 1, "Numeric::ArcCosine(Radians)"},
    {"atan", FrontCodeFunction::Real, 1, "Numeric::ArcTangent(Radians)"},
    {"atan2", FrontCodeFunction::Real, 2, "Numeric::ArcTangent2(Radians)"},
    {"pow", FrontCodeFunction::Real, 2, "Numeric::Pow"},
    {"fmod", FrontCodeFunction::Real, 2, "Numeric::FMod"},
    {"lerp", FrontCodeFunction::Real, 3, "Numeric::Lerp"},
    {"radians", FrontCodeFunction::Real, 1, "Numeric::DegreesToRadians"},
    {"degrees", FrontCodeFunction::Real, 1, "Numeric::RadiansToDegrees"},
    {"min", FrontCodeFunction::Numeric, 2, "Numeric::Min"},
    {"max", FrontCodeFunction::Numeric, 2, "Numeric::Max"},
    {"clamp", FrontCodeFunction::Numeric, 3, "Numeric::Clamp"},
    {"mad", FrontCodeFunction::Numeric, 3, "Numeric::Madd"},
    {"dot", FrontCodeFunction::Dot, 2, StringView()},
    {"length", FrontCodeFunction::Length, 1, "Numeric::Length"},
    {"normalize", FrontCodeFunction::Normalize, 1, "Numeric::Normalize"},
    {"distance", FrontCodeFunction::Distance, 2, "Numeric::Length"},
    {"cross", FrontCodeFunction::Cross, 2, "Vector3::Cross"},
    {"reflect", FrontCodeFunction::Reflect, 2, StringView()},
    {"saturate", FrontCodeFunction::Saturate, 1, "Numeric::Clamp"},
    {"smoothstep", FrontCodeFunction::Smoothstep, 3, StringView()},
    {"step", FrontCodeFunction::Step, 2, StringView()},
    {"sign", FrontCodeFunction::Sign, 1, "Numeric::Sign"},
    {"asint", FrontCodeFunction::AsInt, 1, StringView()},
    {"asfloat", FrontCodeFunction::AsFloat, 1, StringView()},
    {"any", FrontCodeFunction::Any, 1, StringView()},
    {"all", FrontCodeFunction::All, 1, StringView()},
    {"isnan", FrontCodeFunction::IsNan, 1, StringView()},
    {"isinf", FrontCodeFunction::IsInf, 1, StringView()},
    {"isfinite", FrontCodeFunction::IsFinite, 1, StringView()},
    {"mul", FrontCodeFunction::Mul, 2, StringView()},
    {"transpose", FrontCodeFunction::Transpose, 1, StringView()},
};

// float 지수 bit mask·가수 bit mask다(isnan·isinf·isfinite).
constexpr int32 CodeFloatExponentMask = 0x7F800000;
constexpr int32 CodeFloatMantissaMask = 0x007FFFFF;
// smoothstep 전개 t·t·(3 − 2t)의 상수다.
constexpr float CodeSmoothThree = 3.0f;
constexpr float CodeSmoothTwo = 2.0f;
// reflect 전개 i − 2·dot(n, i)·n의 상수다.
constexpr float CodeReflectTwo = 2.0f;
// mul·transpose가 받는 벡터 길이·행렬 변이다.
constexpr uint8 CodeMatrixSide = 4;
// cross가 받는 벡터 길이다.
constexpr uint8 CodeCrossLength = 3;

const CodeFunctionEntry* CodeFindFunction(StringView name) noexcept {
    for (const CodeFunctionEntry& function : CodeFunctionTable) {
        if (function.name == name) {
            return &function;
        }
    }

    return nullptr;
}

bool CodeIsVectorOf(FrontCodeType type, uint8 length) noexcept {
    return !type.IsMatrix() && type.columns == length;
}

bool CodeIsMatrix4(FrontCodeType type) noexcept {
    return type.columns == CodeMatrixSide && type.rows == CodeMatrixSide;
}

// 성분 함수인가(행렬 인자를 받는다).
bool CodeIsElementwise(FrontCodeFunction kind) noexcept {
    switch (kind) {
    case FrontCodeFunction::Real:
    case FrontCodeFunction::Numeric:
    case FrontCodeFunction::Saturate:
    case FrontCodeFunction::Smoothstep:
    case FrontCodeFunction::Step:
    case FrontCodeFunction::Sign:
    case FrontCodeFunction::AsInt:
    case FrontCodeFunction::AsFloat:
        return true;
    default:
        return false;
    }
}

} // namespace

PlumeTypeId PlumeScriptTranslator::CodePlumeTypeOf(FrontCodeType type) noexcept {
    if (CodeIsMatrix4(type)) {
        return type.base == PlumeIrType::Float ? PlumeTypes::Matrix : PlumeTypeId();
    }

    if (type.IsMatrix() || !type.IsValid()) {
        return PlumeTypeId();
    }

    if (type.base == PlumeIrType::Int) {
        return type.IsScalar() ? PlumeTypes::Int : PlumeTypeId();
    }

    if (type.base == PlumeIrType::Bool) {
        return type.IsScalar() ? PlumeTypes::Bool : PlumeTypeId();
    }

    constexpr PlumeTypeId floats[] = {PlumeTypes::Float, PlumeTypes::Vec2, PlumeTypes::Vec3,
                                      PlumeTypes::Vec4};
    return type.columns <= CodeMatrixSide ? floats[type.columns - 1] : PlumeTypeId();
}

FrontCodeType PlumeScriptTranslator::CodeCallShape(Span<const FrontCodeValue> arguments) noexcept {
    FrontCodeType shape{PlumeIrType::Float, 1, 1};
    for (const FrontCodeValue& argument : arguments) {
        if (argument.type.IsScalar()) {
            continue;
        }

        if (shape.IsScalar()) {
            shape.columns = argument.type.columns;
            shape.rows = argument.type.rows;
        } else if (shape.columns != argument.type.columns || shape.rows != argument.type.rows) {
            return FrontCodeType{};
        }
    }

    return shape;
}

FrontCodeValue PlumeScriptTranslator::CodeCall(FrontCodeContext& context, const PlumeCodeNode& at,
                                               Span<const FrontCodeValue> arguments) noexcept {
    for (const FrontCodeValue& argument : arguments) {
        if (argument.IsError()) {
            return FrontCodeValue{};
        }
    }

    const CodeFunctionEntry* function = CodeFindFunction(at.text);
    if (function == nullptr) {
        CodeReport(context, PlumeCompileMessageCode::CodeUnknownFunction, at);
        return FrontCodeValue{};
    }

    const FrontCodeFunction kind = function->kind;
    const bool matrixFunction =
        kind == FrontCodeFunction::Mul || kind == FrontCodeFunction::Transpose;
    const FrontCodeType shape = CodeCallShape(arguments);
    bool anyFloat = false;
    bool anyMatrix = false;
    for (const FrontCodeValue& argument : arguments) {
        anyFloat = anyFloat || argument.type.base == PlumeIrType::Float;
        anyMatrix = anyMatrix || argument.type.IsMatrix();
    }

    // 인자 수, 모양(스칼라가 아닌 인자끼리 같다 — mul은 따로 본다), 행렬은 성분 함수와 mul·
    // transpose만이다.
    if (arguments.Size() != function->arguments || (!shape.IsValid() && !matrixFunction) ||
        (anyMatrix && !CodeIsElementwise(kind) && !matrixFunction)) {
        CodeReport(context, PlumeCompileMessageCode::CodeArgumentMismatch, at);
        return FrontCodeValue{};
    }

    const PlumeIrType numeric = anyFloat ? PlumeIrType::Float : PlumeIrType::Int;
    switch (kind) {
    case FrontCodeFunction::Real:
        return CodeCallEach(context, at, function->op, arguments, shape, PlumeIrType::Float,
                            PlumeIrType::Float);
    case FrontCodeFunction::Numeric:
        return CodeCallEach(context, at, function->op, arguments, shape, numeric, numeric);
    case FrontCodeFunction::Saturate: {
        // saturate(x) = clamp(x, 0, 1).
        const FrontCodeType scalar{PlumeIrType::Float, 1, 1};
        const PlumeIrValue zero[] = {builder_.ConstantFloat(0.0f)};
        const PlumeIrValue one[] = {builder_.ConstantFloat(1.0f)};
        const FrontCodeValue bounded[] = {arguments[0], CodeMake(scalar, zero),
                                          CodeMake(scalar, one)};
        return CodeCallEach(context, at, function->op, bounded, shape, PlumeIrType::Float,
                            PlumeIrType::Float);
    }
    case FrontCodeFunction::Sign: {
        // HLSL sign의 결과는 int다(float 인자는 float 판 뒤 f2i).
        const FrontCodeValue sign =
            CodeCallEach(context, at, function->op, arguments, shape, numeric, numeric);
        return sign.IsError() ? sign : CodeFit(sign, sign.type, PlumeIrType::Int);
    }
    case FrontCodeFunction::Dot:
    case FrontCodeFunction::Reflect:
        return CodeCallDot(kind, arguments, shape,
                           kind == FrontCodeFunction::Dot ? numeric : PlumeIrType::Float);
    case FrontCodeFunction::Length:
    case FrontCodeFunction::Normalize:
    case FrontCodeFunction::Distance: {
        FrontCodeValue value = CodeFit(arguments[0], shape, PlumeIrType::Float);
        if (kind == FrontCodeFunction::Distance) {
            // distance(a, b) = length(a − b).
            value = CodeBinary(context, at, PlumeCodeOperator::Subtract, value,
                               CodeFit(arguments[1], shape, PlumeIrType::Float));
        }

        if (value.IsError()) {
            return FrontCodeValue{};
        }

        const FrontCodeType result = kind == FrontCodeFunction::Normalize
                                         ? value.type
                                         : FrontCodeType{PlumeIrType::Float, 1, 1};
        const FrontCodeValue whole[] = {value};
        return CodeCallWhole(context, at, function->op, whole, result);
    }
    case FrontCodeFunction::Cross: {
        if (!CodeIsVectorOf(arguments[0].type, CodeCrossLength) ||
            !CodeIsVectorOf(arguments[1].type, CodeCrossLength)) {
            CodeReport(context, PlumeCompileMessageCode::CodeArgumentMismatch, at);
            return FrontCodeValue{};
        }

        const FrontCodeType vector{PlumeIrType::Float, CodeCrossLength, 1};
        const FrontCodeValue vectors[] = {CodeFit(arguments[0], vector, PlumeIrType::Float),
                                          CodeFit(arguments[1], vector, PlumeIrType::Float)};
        return CodeCallWhole(context, at, function->op, vectors, vector);
    }
    case FrontCodeFunction::Smoothstep:
    case FrontCodeFunction::Step:
    case FrontCodeFunction::AsInt:
    case FrontCodeFunction::AsFloat:
    case FrontCodeFunction::IsNan:
    case FrontCodeFunction::IsInf:
    case FrontCodeFunction::IsFinite:
        return CodeCallComponents(context, at, kind, arguments, shape);
    case FrontCodeFunction::Any:
    case FrontCodeFunction::All: {
        const FrontCodeValue value = CodeFit(arguments[0], shape, PlumeIrType::Bool);
        if (value.IsError()) {
            return FrontCodeValue{};
        }

        const PlumeVmOp fold =
            kind == FrontCodeFunction::Any ? PlumeVmOp::LogicOr : PlumeVmOp::LogicAnd;
        PlumeIrValue folded = CodeComponent(value, 0);
        for (uint32 index = 1; index < shape.Count(); ++index) {
            const PlumeIrValue pair[] = {folded, CodeComponent(value, index)};
            folded = builder_.Compute(fold, pair);
        }

        const PlumeIrValue result[] = {folded};
        return CodeMake(FrontCodeType{PlumeIrType::Bool, 1, 1}, result);
    }
    case FrontCodeFunction::Mul:
        return CodeCallMul(context, at, arguments);
    case FrontCodeFunction::Transpose: {
        if (!CodeIsMatrix4(arguments[0].type)) {
            CodeReport(context, PlumeCompileMessageCode::CodeArgumentMismatch, at);
            return FrontCodeValue{};
        }

        return CodeTranspose(arguments[0]);
    }
    }

    CodeReport(context, PlumeCompileMessageCode::InternalError, at);
    return FrontCodeValue{};
}

FrontCodeValue PlumeScriptTranslator::CodeCallDot(FrontCodeFunction kind,
                                                  Span<const FrontCodeValue> arguments,
                                                  FrontCodeType shape, PlumeIrType base) noexcept {
    const FrontCodeValue a = CodeFit(arguments[0], shape, base);
    const FrontCodeValue b = CodeFit(arguments[1], shape, base);
    if (a.IsError() || b.IsError()) {
        return FrontCodeValue{};
    }

    PlumeIrValue left[FrontCodeMaxComponents];
    PlumeIrValue right[FrontCodeMaxComponents];
    for (uint32 index = 0; index < shape.Count(); ++index) {
        left[index] = CodeComponent(a, index);
        right[index] = CodeComponent(b, index);
    }

    const Span<const PlumeIrValue> first(left, shape.Count());
    const Span<const PlumeIrValue> second(right, shape.Count());
    if (kind == FrontCodeFunction::Dot) {
        // 그래프 Numeric::Dot과 같은 전개(float mad 사슬, int muli·addi)다.
        const PlumeIrValue dot[] = {OpDot(first, second, base == PlumeIrType::Int)};
        return CodeMake(FrontCodeType{base, 1, 1}, dot);
    }

    // reflect(i, n) = i − 2·dot(n, i)·n.
    const PlumeIrValue scale[] = {builder_.ConstantFloat(CodeReflectTwo),
                                  OpDot(second, first, false)};
    const PlumeIrValue twice = builder_.Compute(PlumeVmOp::Mul, scale);
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 index = 0; index < shape.Count(); ++index) {
        const PlumeIrValue product[] = {twice, right[index]};
        const PlumeIrValue difference[] = {left[index], builder_.Compute(PlumeVmOp::Mul, product)};
        components[index] = builder_.Compute(PlumeVmOp::Sub, difference);
    }

    return CodeMake(FrontCodeType{PlumeIrType::Float, shape.columns, 1},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

FrontCodeValue PlumeScriptTranslator::CodeCallMul(FrontCodeContext& context,
                                                  const PlumeCodeNode& at,
                                                  Span<const FrontCodeValue> arguments) noexcept {
    // 인자는 그래프 핀 순서(행렬, 벡터)다: mul(v, m) = MatrixVectorMultiply(m, v)(행 벡터 —
    // R[j] = Σk v[k]·m[k][j]), mul(m, v) = MatrixVectorMultiply(transpose(m), v)(열 벡터),
    // mul(a, b) = MatrixMultiply(a, b) — 6.12.5절 행렬 규약.
    const FrontCodeType left = arguments[0].type;
    const FrontCodeType right = arguments[1].type;
    const FrontCodeType vector{PlumeIrType::Float, CodeMatrixSide, 1};
    const FrontCodeType matrix{PlumeIrType::Float, CodeMatrixSide, CodeMatrixSide};
    const bool leftMatrix = CodeIsMatrix4(left);
    const bool rightMatrix = CodeIsMatrix4(right);
    const bool leftVector = CodeIsVectorOf(left, CodeMatrixSide);
    const bool rightVector = CodeIsVectorOf(right, CodeMatrixSide);
    if (!(leftMatrix && rightMatrix) && !(leftVector && rightMatrix) &&
        !(leftMatrix && rightVector)) {
        CodeReport(context, PlumeCompileMessageCode::CodeArgumentMismatch, at);
        return FrontCodeValue{};
    }

    const FrontCodeValue a = CodeFit(arguments[0], left, PlumeIrType::Float);
    const FrontCodeValue b = CodeFit(arguments[1], right, PlumeIrType::Float);
    if (a.IsError() || b.IsError()) {
        return FrontCodeValue{};
    }

    if (leftMatrix && rightMatrix) {
        const FrontCodeValue pair[] = {a, b};
        return CodeCallWhole(context, at, "Matrix::MatrixMultiply", pair, matrix);
    }

    if (leftVector) {
        const FrontCodeValue pair[] = {b, a};
        return CodeCallWhole(context, at, "Matrix::MatrixVectorMultiply", pair, vector);
    }

    const FrontCodeValue transposed = CodeTranspose(a);

    const FrontCodeValue pair[] = {transposed, b};
    return CodeCallWhole(context, at, "Matrix::MatrixVectorMultiply", pair, vector);
}

FrontCodeValue PlumeScriptTranslator::CodeTranspose(const FrontCodeValue& matrix) noexcept {
    // 성분 자리만 바꾼다(그래프 Matrix::Transpose와 같은 재배치 — 성분 형은 그대로라 int·bool
    // 행렬도 된다).
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 row = 0; row < CodeMatrixSide; ++row) {
        for (uint32 column = 0; column < CodeMatrixSide; ++column) {
            components[row * CodeMatrixSide + column] =
                CodeComponent(matrix, column * CodeMatrixSide + row);
        }
    }

    return CodeMake(matrix.type, Span<const PlumeIrValue>(components, matrix.type.Count()));
}

FrontCodeValue PlumeScriptTranslator::CodeCallEach(FrontCodeContext& context,
                                                   const PlumeCodeNode& at, StringView opName,
                                                   Span<const FrontCodeValue> arguments,
                                                   FrontCodeType shape, PlumeIrType base,
                                                   PlumeIrType result) noexcept {
    const PlumeOpLowering* lowering = FindPlumeOpLowering(opName);
    if (lowering == nullptr || arguments.Size() > FrontCodeMaxArguments) {
        CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, opName);
        return FrontCodeValue{};
    }

    FrontCodeValue fitted[FrontCodeMaxArguments];
    for (usize index = 0; index < arguments.Size(); ++index) {
        fitted[index] = CodeFit(arguments[index], shape, base);
        if (fitted[index].IsError()) {
            return FrontCodeValue{};
        }
    }

    // 성분마다 스칼라 값으로 부른다(그래프 벡터 Op도 성분마다 같은 VM 연산이다).
    const PlumeTypeId scalarType = CodePlumeTypeOf(FrontCodeType{base, 1, 1});
    const PlumeTypeId resultType = CodePlumeTypeOf(FrontCodeType{result, 1, 1});
    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 component = 0; component < shape.Count(); ++component) {
        uint32 inputs[FrontCodeMaxArguments] = {};
        for (usize index = 0; index < arguments.Size(); ++index) {
            const PlumeIrValue part[] = {CodeComponent(fitted[index], component)};
            inputs[index] = MakeValue(scalarType, part);
        }

        const uint32 value = LowerOpForm(*lowering, Span<const uint32>(inputs, arguments.Size()),
                                         resultType, context.node, Name());
        if (outOfMemory_ || values_[value].IsError()) {
            // 인자는 위에서 맞췄으므로 여기 오는 오류는 번역기 결함이다(그래프 꼴 메시지에 코드
            // 자리가 없어 자리 있는 InternalError를 더 남긴다).
            if (!outOfMemory_) {
                CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, opName);
            }

            context.failed = true;
            return FrontCodeValue{};
        }

        components[component] = Components(value)[0];
    }

    return CodeMake(FrontCodeType{result, shape.columns, shape.rows},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

FrontCodeValue PlumeScriptTranslator::CodeCallWhole(FrontCodeContext& context,
                                                    const PlumeCodeNode& at, StringView opName,
                                                    Span<const FrontCodeValue> arguments,
                                                    FrontCodeType result) noexcept {
    const PlumeOpLowering* lowering = FindPlumeOpLowering(opName);
    const PlumeTypeId resultType = CodePlumeTypeOf(result);
    if (lowering == nullptr || !resultType.IsValid() || arguments.Size() > FrontCodeMaxArguments) {
        CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, opName);
        return FrontCodeValue{};
    }

    uint32 inputs[FrontCodeMaxArguments] = {};
    for (usize index = 0; index < arguments.Size(); ++index) {
        const FrontCodeValue& argument = arguments[index];
        const PlumeTypeId type = CodePlumeTypeOf(argument.type);
        if (argument.IsError() || !type.IsValid()) {
            CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, opName);
            return FrontCodeValue{};
        }

        PlumeIrValue parts[FrontCodeMaxComponents];
        for (uint32 component = 0; component < argument.type.Count(); ++component) {
            parts[component] = CodeComponent(argument, component);
        }

        inputs[index] = MakeValue(type, Span<const PlumeIrValue>(parts, argument.type.Count()));
    }

    const uint32 value = LowerOpForm(*lowering, Span<const uint32>(inputs, arguments.Size()),
                                     resultType, context.node, Name());
    if (outOfMemory_ || values_[value].IsError()) {
        // 인자는 호출 쪽에서 맞췄으므로 여기 오는 오류는 번역기 결함이다(자리 있는 InternalError).
        if (!outOfMemory_) {
            CodeReportSubject(context, PlumeCompileMessageCode::InternalError, at, opName);
        }

        context.failed = true;
        return FrontCodeValue{};
    }

    return CodeMake(result, Components(value));
}

FrontCodeValue PlumeScriptTranslator::CodeCallComponents(FrontCodeContext& context,
                                                         const PlumeCodeNode& at,
                                                         FrontCodeFunction kind,
                                                         Span<const FrontCodeValue> arguments,
                                                         FrontCodeType shape) noexcept {
    // 인자 성분 형: asint·asfloat는 bool만 int로 바꾸고(bit 그대로), 나머지는 float이다.
    const bool bitCast = kind == FrontCodeFunction::AsInt || kind == FrontCodeFunction::AsFloat;
    FrontCodeValue fitted[FrontCodeMaxArguments];
    for (usize index = 0; index < arguments.Size(); ++index) {
        const PlumeIrType from = arguments[index].type.base;
        const PlumeIrType base =
            bitCast ? (from == PlumeIrType::Bool ? PlumeIrType::Int : from) : PlumeIrType::Float;
        fitted[index] = CodeFit(arguments[index], shape, base);
        if (fitted[index].IsError()) {
            return FrontCodeValue{};
        }
    }

    PlumeIrType resultBase = PlumeIrType::Float;
    if (kind == FrontCodeFunction::AsInt) {
        resultBase = PlumeIrType::Int;
    } else if (kind == FrontCodeFunction::IsNan || kind == FrontCodeFunction::IsInf ||
               kind == FrontCodeFunction::IsFinite) {
        resultBase = PlumeIrType::Bool;
    }

    PlumeIrValue components[FrontCodeMaxComponents];
    for (uint32 component = 0; component < shape.Count(); ++component) {
        const PlumeIrValue first = CodeComponent(fitted[0], component);
        PlumeIrValue value;
        switch (kind) {
        case FrontCodeFunction::Step: {
            // step(y, x)는 x ≥ y면 1이다(VM step 인자 순서 그대로 — 7.12절).
            const PlumeIrValue pair[] = {first, CodeComponent(fitted[1], component)};
            value = builder_.Compute(PlumeVmOp::Step, pair);
            break;
        }
        case FrontCodeFunction::Smoothstep:
            value = CodeSmoothstep(first, CodeComponent(fitted[1], component),
                                   CodeComponent(fitted[2], component));
            break;
        case FrontCodeFunction::AsInt: {
            const PlumeIrValue source[] = {first};
            value = builder_.TypeOf(first) == PlumeIrType::Float
                        ? builder_.Compute(PlumeVmOp::Fasi, source)
                        : first;
            break;
        }
        case FrontCodeFunction::AsFloat: {
            const PlumeIrValue source[] = {first};
            value = builder_.TypeOf(first) == PlumeIrType::Int
                        ? builder_.Compute(PlumeVmOp::Iasf, source)
                        : first;
            break;
        }
        case FrontCodeFunction::IsNan:
        case FrontCodeFunction::IsInf:
        case FrontCodeFunction::IsFinite:
            value = CodeFloatClass(kind, first);
            break;
        default:
            CodeReport(context, PlumeCompileMessageCode::InternalError, at);
            return FrontCodeValue{};
        }

        components[component] = value;
    }

    return CodeMake(FrontCodeType{resultBase, shape.columns, shape.rows},
                    Span<const PlumeIrValue>(components, shape.Count()));
}

PlumeIrValue PlumeScriptTranslator::CodeSmoothstep(PlumeIrValue lower, PlumeIrValue upper,
                                                   PlumeIrValue input) noexcept {
    // t = saturate((x − a) / (b − a)), t·(t·(3 − 2t))(DXC 곱 순서).
    const PlumeIrValue offset[] = {input, lower};
    const PlumeIrValue range[] = {upper, lower};
    const PlumeIrValue ratio[] = {builder_.Compute(PlumeVmOp::Sub, offset),
                                  builder_.Compute(PlumeVmOp::Sub, range)};
    const PlumeIrValue clamp[] = {builder_.Compute(PlumeVmOp::Div, ratio),
                                  builder_.ConstantFloat(0.0f), builder_.ConstantFloat(1.0f)};
    const PlumeIrValue unit = builder_.Compute(PlumeVmOp::Clamp, clamp);
    const PlumeIrValue twice[] = {builder_.ConstantFloat(CodeSmoothTwo), unit};
    const PlumeIrValue rest[] = {builder_.ConstantFloat(CodeSmoothThree),
                                 builder_.Compute(PlumeVmOp::Mul, twice)};
    const PlumeIrValue inner[] = {unit, builder_.Compute(PlumeVmOp::Sub, rest)};
    const PlumeIrValue outer[] = {unit, builder_.Compute(PlumeVmOp::Mul, inner)};
    return builder_.Compute(PlumeVmOp::Mul, outer);
}

PlumeIrValue PlumeScriptTranslator::CodeFloatClass(FrontCodeFunction kind,
                                                   PlumeIrValue value) noexcept {
    // 지수 bit가 모두 1이면 무한·NaN이고 가수가 0이 아니면 NaN이다.
    const PlumeIrValue exponentMask = builder_.ConstantInt(CodeFloatExponentMask);
    const PlumeIrValue source[] = {value};
    const PlumeIrValue bits = builder_.Compute(PlumeVmOp::Fasi, source);
    const PlumeIrValue exponentParts[] = {bits, exponentMask};
    const PlumeIrValue full[] = {builder_.Compute(PlumeVmOp::BitAnd, exponentParts), exponentMask};
    if (kind == FrontCodeFunction::IsFinite) {
        return builder_.Compute(PlumeVmOp::CmpNeqI, full);
    }

    const PlumeIrValue mantissaParts[] = {bits, builder_.ConstantInt(CodeFloatMantissaMask)};
    const PlumeIrValue mantissa[] = {builder_.Compute(PlumeVmOp::BitAnd, mantissaParts),
                                     builder_.ConstantInt(0)};
    const PlumeIrValue pair[] = {
        builder_.Compute(PlumeVmOp::CmpEqI, full),
        builder_.Compute(kind == FrontCodeFunction::IsNan ? PlumeVmOp::CmpNeqI : PlumeVmOp::CmpEqI,
                         mantissa)};
    return builder_.Compute(PlumeVmOp::LogicAnd, pair);
}

} // namespace rocks::plume_compiler_detail
