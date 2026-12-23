#include "PlumeScriptTranslator.h"

#include "PlumeNumericOutput.h"
#include "PlumeOpLowering.h"
#include "PlumeVmIntRules.h"

#include <Base/NumericLimits.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumePinType.h>

// 단계 스크립트 번역기의 연산 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.5절).
// 공통 순서(입력 값 → 수치 제한 → 위치 검사 → 출력 타입 → static 접기 → 계산 꼴 → 성분 맞춤)
// 뒤에 낮추기 표(PlumeOpLowering)의 꼴대로 성분마다 IR을 낸다. 식은 UE 연산 HLSL 식 글과
// NiagaraEmitterInstanceShader.usf 도움 함수를 옮긴 것이다.
namespace rocks::plume_compiler_detail {

namespace {

// 접기의 입력 수 조건이다(UE 함수가 다른 수면 0을 낸다).
constexpr usize OpsUnaryInputs = 1;
constexpr usize OpsBinaryInputs = 2;
constexpr usize OpsTernaryInputs = 3;

// 위치 규칙의 위치 입력 수다(UE InputTypeValidationFunction·CustomNumericResolveFunction).
constexpr uint32 OpsAddMaxPositions = 1;
constexpr uint32 OpsMultiplyAddMaxPositions = 1;
constexpr uint32 OpsSubtractMaxPositions = 2;
constexpr uint32 OpsPairPositions = 2;
constexpr uint32 OpsClampPositions = 3;
// Madd·Lerp 검사가 보는 셋째 입력(C)이다.
constexpr usize OpsThirdInput = 2;

// asin·acos 입력 자르기 범위다(UE clamp(x, -1.0f, 1.0f)).
constexpr float OpsUnitLow = -1.0f;
constexpr float OpsUnitHigh = 1.0f;

// 행렬(4 × 4, 성분 번호 행 × 4 + 열)과 3성분 벡터다.
constexpr usize OpsMatrixSide = 4;
constexpr usize OpsMatrixComponents = OpsMatrixSide * OpsMatrixSide;
constexpr usize OpsVector3 = 3;
// TransformPosition·TransformVector가 쓰는 행렬 행 수다(w 행은 따로).
constexpr usize OpsTransformRows = 3;
// noise 차원 상한이다(UE "Only 1, 2 and 3D noise is available").
constexpr usize OpsNoiseMaxDimensions = 3;

// seed 난수 rand3·rand4 상수다(UE NiagaraEmitterInstanceShader.usf — LCG 곱수·더하기, 섞기 두
// 번, 위 24 bit).
constexpr int32 OpsRandMultiplier = 1664525;
constexpr int32 OpsRandIncrement = 1013904223;
constexpr usize OpsRandRounds = 2;
constexpr int32 OpsRandSeedShift = 16;
constexpr int32 OpsRandMantissaShift = 8;
constexpr int32 OpsRandMantissaMask = 0x00FFFFFF;
constexpr usize OpsRand3Width = 3;
constexpr usize OpsRand4Width = PlumeOpRandLanes;
// seed 호출마다 번호가 느는 양이다(UE RandomCounterDeterministic += 1).
constexpr int32 OpsSeedCounterStep = 1;
// 2⁻²⁴·2²⁴다(UE / 16777216.0·* 16777216.0 — 2의 거듭제곱이라 곱과 나눗셈이 같은 값).
constexpr float OpsMantissaScale = 1.0f / 16777216.0f;
constexpr float OpsMantissaRange = 16777216.0f;

// 해시 상수다(UE hash_single·hash).
constexpr int32 OpsHashXor = 61;
constexpr int32 OpsHashShiftHigh = 16;
constexpr int32 OpsHashShiftAdd = 3;
constexpr int32 OpsHashShiftMix = 4;
constexpr int32 OpsHashMultiplier = 0x27D4EB2D;
constexpr int32 OpsHashShiftFinal = 15;
constexpr int32 OpsHashSecondMultiplier = 31;

// 둘 비교의 접기다(UE: 입력이 둘이 아니면 0).
int32 OpsFoldCompare(PlumeOpFold fold, Span<const int32> values) noexcept {
    if (values.Size() != OpsBinaryInputs) {
        return 0;
    }

    const int32 a = values[0];
    const int32 b = values[1];
    switch (fold) {
    case PlumeOpFold::Less:
        return a < b ? 1 : 0;
    case PlumeOpFold::LessEqual:
        return a <= b ? 1 : 0;
    case PlumeOpFold::Greater:
        return a > b ? 1 : 0;
    case PlumeOpFold::GreaterEqual:
        return a >= b ? 1 : 0;
    case PlumeOpFold::Equal:
        return a == b ? 1 : 0;
    default:
        return a != b ? 1 : 0;
    }
}

// 왼쪽부터 접기 한 걸음이다.
int32 OpsFoldStep(PlumeOpFold fold, int32 result, int32 value) noexcept {
    switch (fold) {
    case PlumeOpFold::Add:
        return VmIntAdd(result, value);
    case PlumeOpFold::Subtract:
        return VmIntSub(result, value);
    case PlumeOpFold::Multiply:
        return VmIntMul(result, value);
    case PlumeOpFold::Divide:
        return VmIntDivide(result, value);
    case PlumeOpFold::And:
        return result != 0 && value != 0 ? 1 : 0;
    default:
        return result != 0 || value != 0 ? 1 : 0;
    }
}

// static 입력 모두의 접기다(UE StaticVariableResolveFunction 그대로 — 6.12.5절 공통 순서 5).
// 접지 않는 연산(fold None)이면 false다.
bool OpsFoldStatic(PlumeOpFold fold, Span<const int32> values, int32& out) noexcept {
    switch (fold) {
    case PlumeOpFold::None:
        return false;
    case PlumeOpFold::Add:
    case PlumeOpFold::Subtract:
    case PlumeOpFold::Multiply:
    case PlumeOpFold::Divide:
    case PlumeOpFold::And:
    case PlumeOpFold::Or: {
        // UE: 입력이 없으면 0, 하나면 그 값, 그 밖은 왼쪽부터.
        int32 result = values.IsEmpty() ? 0 : values[0];
        for (usize index = 1; index < values.Size(); ++index) {
            result = OpsFoldStep(fold, result, values[index]);
        }

        out = result;
        return true;
    }
    case PlumeOpFold::OneMinus:
    case PlumeOpFold::Negate:
    case PlumeOpFold::Not:
        if (values.Size() != OpsUnaryInputs) {
            out = 0;
        } else if (fold == PlumeOpFold::OneMinus) {
            out = VmIntSub(1, values[0]);
        } else if (fold == PlumeOpFold::Negate) {
            out = VmIntSub(0, values[0]);
        } else {
            out = values[0] == 0 ? 1 : 0;
        }

        return true;
    case PlumeOpFold::Select:
        out = values.Size() == OpsTernaryInputs ? (values[0] != 0 ? values[1] : values[2]) : 0;
        return true;
    default:
        out = OpsFoldCompare(fold, values);
        return true;
    }
}

// static 접기 결과를 담을 수 있는 타입이다(int32 기반 static 타입 — int·bool·enum).
bool OpsStaticFoldable(PlumeTypeId type) noexcept {
    if (type == PlumeTypes::Int || type == PlumeTypes::Bool) {
        return true;
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::Enum;
}

uint32 OpsCountPositions(Span<const PlumeTypeId> types) noexcept {
    uint32 count = 0;
    for (const PlumeTypeId type : types) {
        count += type == PlumeTypes::Position ? 1u : 0u;
    }

    return count;
}

bool OpsThirdIsPosition(Span<const PlumeTypeId> types) noexcept {
    return types.Size() > OpsThirdInput && types[OpsThirdInput] == PlumeTypes::Position;
}

// 위치 검사다(UE InputTypeValidationFunction — 6.12.5절 위치 규칙 표). 걸리면 code에 메시지 종류를
// 두고 true다.
bool OpsPositionWarning(PlumeOpPositionRule rule, Span<const PlumeTypeId> types,
                        PlumeCompileMessageCode& code) noexcept {
    const uint32 positions = OpsCountPositions(types);
    switch (rule) {
    case PlumeOpPositionRule::None:
        return false;
    case PlumeOpPositionRule::NoPosition:
        code = PlumeCompileMessageCode::PositionOperand;
        return positions > 0;
    case PlumeOpPositionRule::Add:
        code = PlumeCompileMessageCode::AddPositions;
        return positions > OpsAddMaxPositions;
    case PlumeOpPositionRule::Subtract:
        code = PlumeCompileMessageCode::SubtractPositions;
        return positions > OpsSubtractMaxPositions;
    case PlumeOpPositionRule::MultiplyAdd:
        code = PlumeCompileMessageCode::MultiplyAddPositions;
        return positions > 0 &&
               (positions > OpsMultiplyAddMaxPositions || !OpsThirdIsPosition(types));
    case PlumeOpPositionRule::Lerp:
        code = PlumeCompileMessageCode::LerpPositions;
        return positions > 0 && (positions != OpsPairPositions || OpsThirdIsPosition(types));
    case PlumeOpPositionRule::Clamp:
        code = PlumeCompileMessageCode::ClampPositions;
        return positions > 0 && positions != OpsClampPositions;
    case PlumeOpPositionRule::Min:
        code = PlumeCompileMessageCode::MinPositions;
        return positions > 0 && positions != OpsPairPositions;
    case PlumeOpPositionRule::Max:
        code = PlumeCompileMessageCode::MaxPositions;
        return positions > 0 && positions != OpsPairPositions;
    case PlumeOpPositionRule::Compare:
        code = PlumeCompileMessageCode::ComparePositions;
        return positions > 0 && positions != OpsPairPositions;
    }

    return false;
}

// Custom 출력 타입이다(UE CustomNumericResolveFunction — 위치 규칙의 출력 칸, 아니면 Largest).
PlumeTypeId OpsCustomOutputType(PlumeOpPositionRule rule, Span<const PlumeTypeId> types) noexcept {
    const uint32 positions = OpsCountPositions(types);
    bool position = false;
    switch (rule) {
    case PlumeOpPositionRule::Add:
        position = positions > 0;
        break;
    case PlumeOpPositionRule::Subtract:
        if (positions > 1) {
            return PlumeTypes::Vec3;
        }

        position = positions == 1;
        break;
    case PlumeOpPositionRule::MultiplyAdd:
        position = positions == 1;
        break;
    case PlumeOpPositionRule::Lerp:
    case PlumeOpPositionRule::Min:
    case PlumeOpPositionRule::Max:
        position = positions == OpsPairPositions;
        break;
    case PlumeOpPositionRule::Clamp:
        position = positions == OpsClampPositions;
        break;
    default:
        break;
    }

    return position ? PlumeTypes::Position
                    : PlumeNumericOutputType(types, PlumeNumericOutputTypeSelection::Largest);
}

// 계산 꼴의 VM 연산이다.
PlumeVmOp OpsFormOp(const PlumeOpLowering& lowering, PlumeIrType domain) noexcept {
    if (domain == PlumeIrType::Int) {
        return lowering.intOp;
    }

    return domain == PlumeIrType::Bool ? lowering.boolOp : lowering.floatOp;
}

} // namespace

bool PlumeScriptTranslator::LowerOp(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = GraphNodeOf(node);
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeOpNodeProperties>::Schema());
    auto opName =
        reader ? reader.Value().ReadText("op") : Result<StringView>::Failure(reader.Error());
    const PlumeOp* op = opName ? FindPlumeOp(opName.Value()) : nullptr;
    if (op == nullptr) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(),
               opName ? opName.Value() : StringView());
        return FailOutputs(node);
    }

    // 낮추기 표는 연산 표 전부를 덮는다(시험 PlumeCompiler_OpLoweringCoversTable). 없으면 결함이다.
    const PlumeOpLowering* lowering = FindPlumeOpLowering(op->name);
    if (lowering == nullptr) {
        Report(PlumeCompileMessageCode::InternalError, graphNode.id, Name(), op->name);
        return FailOutputs(node);
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 입력 값: genericNumeric 핀은 연결된 값의 타입(연결이 없으면 UnresolvedNumeric — UE). 수치
    // 제한은 연산 표의 genericNumeric 핀만 본다(pinTypes로 타입을 정한 핀 포함 — UE는 숫자 구조체
    // 핀을 본다. 더한 입력은 보지 않는다).
    Array<uint32> inputs(allocator_);
    Array<PlumeTypeId> types(allocator_);
    bool failed = false;
    usize declared = 0;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        const PlumePinTypeRef pinType = PlumePinTypeOf(pin.type);
        const uint32 value = InputValue(node, pin.key, pinType);
        const bool error = values_[value].IsError();
        failed = failed || error;
        if (!error && declared < op->inputs.Size() &&
            op->inputs[declared].type == PlumeTypes::GenericNumeric) {
            const bool floatType = PlumeIsFloatPrimitive(values_[value].type);
            if (floatType && !op->numericsCanBeFloats) {
                Report(PlumeCompileMessageCode::FloatNumericInput, graphNode.id, pin.key, op->name);
                failed = true;
            } else if (!floatType && !op->numericsCanBeIntegers) {
                Report(PlumeCompileMessageCode::IntegerNumericInput, graphNode.id, pin.key,
                       op->name);
                failed = true;
            }
        }

        ++declared;
        if (!inputs.TryPushBack(value) || !types.TryPushBack(values_[value].type)) {
            outOfMemory_ = true;
            return true;
        }
    }

    PlumeCompileMessageCode warning = PlumeCompileMessageCode::InternalError;
    if (!failed && OpsPositionWarning(op->positionRule, types.View(), warning)) {
        Report(warning, graphNode.id, Name(), op->name);
    }

    // 입력이 모두 static이면 컴파일 때 접는다(UE StaticVariableResolveFunction).
    Array<int32> statics(allocator_);
    bool allStatic = !failed && !inputs.IsEmpty() && lowering->fold != PlumeOpFold::None;
    for (const uint32 input : inputs) {
        int32 value = 0;
        allStatic = allStatic && StaticOf(input, value);
        if (allStatic && !statics.TryPushBack(value)) {
            outOfMemory_ = true;
            return true;
        }
    }

    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        if (failed) {
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        PlumeTypeId outputType = PlumePinTypeOf(pin.type).type;
        if (outputType == PlumeTypes::GenericNumeric) {
            outputType = op->numericOutputMode == PlumeNumericOutputTypeSelection::Custom
                             ? OpsCustomOutputType(op->positionRule, types.View())
                             : PlumeNumericOutputType(types.View(), op->numericOutputMode);
        }

        if (outputType == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, graphNode.id, pin.key, op->name);
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        int32 folded = 0;
        if (allStatic && OpsStaticFoldable(outputType) &&
            OpsFoldStatic(lowering->fold, statics.View(), folded)) {
            AddOutput(node, pin.key, MakeStatic(outputType, folded));
            continue;
        }

        AddOutput(node, pin.key,
                  LowerOpForm(*lowering, inputs.View(), outputType, graphNode.id, pin.key));
    }

    return true;
}

uint32 PlumeScriptTranslator::LowerOpForm(const PlumeOpLowering& lowering,
                                          Span<const uint32> inputs, PlumeTypeId outputType,
                                          Guid node, Name pin) noexcept {
    switch (lowering.form) {
    case PlumeOpForm::Fold:
    case PlumeOpForm::Map:
    case PlumeOpForm::ConstantLeft:
    case PlumeOpForm::ScaleInput:
    case PlumeOpForm::Inverse:
    case PlumeOpForm::Angle:
    case PlumeOpForm::InverseAngle:
    case PlumeOpForm::MultiplyAdd:
    case PlumeOpForm::Modulo:
    case PlumeOpForm::Random:
    case PlumeOpForm::LogicEqual:
        return OpElementwise(lowering, inputs, outputType, node, pin);
    case PlumeOpForm::Constant:
    case PlumeOpForm::ExecIndex:
        return OpConstant(lowering, outputType, node, pin);
    case PlumeOpForm::Noise:
    case PlumeOpForm::Dot:
    case PlumeOpForm::Normalize:
    case PlumeOpForm::Length:
    case PlumeOpForm::Distance:
        return OpReduce(lowering, inputs, outputType, node, pin);
    case PlumeOpForm::Compare:
        return OpCompare(lowering, inputs, outputType, node, pin);
    case PlumeOpForm::SeededRandom:
        return OpSeededRandom(lowering, inputs, outputType, node, pin);
    case PlumeOpForm::HashInteger:
    case PlumeOpForm::HashFloat:
        return OpHash(lowering, inputs, outputType, node, pin);
    case PlumeOpForm::StaticSelect:
        // static 입력은 접기에서 끝났다 — 여기 오면 입력이 static이 아니다.
        Report(PlumeCompileMessageCode::StaticNotResolved, node, pin, lowering.name);
        return ErrorValue();
    case PlumeOpForm::Transpose:
    case PlumeOpForm::Row:
    case PlumeOpForm::MatrixMultiply:
    case PlumeOpForm::MatrixVector:
    case PlumeOpForm::TransformPosition:
    case PlumeOpForm::TransformVector:
    case PlumeOpForm::Cross:
        return OpMatrix(lowering, inputs, outputType, node, pin);
    }

    Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
    return ErrorValue();
}

bool PlumeScriptTranslator::OpOutputComponents(PlumeTypeId type, Guid node, Name pin,
                                               Array<PlumeIrType>& out) noexcept {
    if (!ComponentTypes(type, out) || out.IsEmpty()) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
        return false;
    }

    // 성분 형이 섞인 타입(struct)은 연산이 받지 않는다.
    for (const PlumeIrType component : out) {
        if (component != out[0]) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, type);
            return false;
        }
    }

    return true;
}

usize PlumeScriptTranslator::OpWidth(Span<const uint32> inputs) noexcept {
    usize width = 0;
    for (const uint32 input : inputs) {
        const usize size = Components(input).Size();
        width = size > width ? size : width;
    }

    return width;
}

bool PlumeScriptTranslator::OpOperands(Span<const uint32> inputs, usize count, Guid node, Name pin,
                                       Array<PlumeIrValue>& out) noexcept {
    out.Clear();
    if (!out.TryResize(inputs.Size() * count)) {
        outOfMemory_ = true;
        return false;
    }

    for (usize input = 0; input < inputs.Size(); ++input) {
        // Components는 static 값의 상수를 만들 수 있어 Span을 바로 옮겨 둔다.
        const Span<const PlumeIrValue> parts = Components(inputs[input]);
        if (outOfMemory_) {
            // Components가 할당 실패로 빈 Span을 냈다 — 번역은 OutOfMemory로 끝난다.
            return false;
        }

        if (parts.Size() != 1 && parts.Size() != count) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[input]].type);
            return false;
        }

        for (usize index = 0; index < count; ++index) {
            out[input * count + index] = parts[parts.Size() == 1 ? 0 : index];
        }
    }

    return true;
}

bool PlumeScriptTranslator::OpDomain(Span<const uint32> inputs, Array<PlumeIrValue>& operands,
                                     usize count, const PlumeOpDomainForms& forms,
                                     PlumeIrType outComponent, Guid node, Name pin,
                                     PlumeIrType& domain) noexcept {
    bool allInt = true;
    for (usize index = 0; index < operands.Size(); ++index) {
        const PlumeIrType type = builder_.TypeOf(operands[index]);
        allInt = allInt && type == PlumeIrType::Int;
        // 논리 연산은 Bool만, 다른 연산은 Bool을 받지 않는다.
        const bool rejected = forms.boolean ? type != PlumeIrType::Bool : type == PlumeIrType::Bool;
        if (rejected) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[count == 0 ? 0 : index / count]].type);
            return false;
        }
    }

    if (forms.boolean) {
        domain = PlumeIrType::Bool;
        return true;
    }

    if (forms.integer && allInt && outComponent != PlumeIrType::Float) {
        domain = PlumeIrType::Int;
        return true;
    }

    if (!forms.real) {
        // 정수만 받는 연산(bit)에 float 성분이 왔다.
        for (usize index = 0; index < operands.Size(); ++index) {
            if (builder_.TypeOf(operands[index]) != PlumeIrType::Int) {
                ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                           values_[inputs[count == 0 ? 0 : index / count]].type);
                return false;
            }
        }
    }

    // 실수 꼴: Int 성분은 i2f로 바꾼다(HLSL 암시 변환).
    domain = PlumeIrType::Float;
    for (PlumeIrValue& operand : operands) {
        operand = ConvertComponent(operand, PlumeIrType::Float);
    }

    return true;
}

uint32 PlumeScriptTranslator::OpResult(PlumeTypeId outputType, Span<const PlumeIrType> outTypes,
                                       Array<PlumeIrValue>& results) noexcept {
    // 결과 성분을 출력 성분 형으로 바꾼다(실수 꼴의 Int 출력은 f2i — HLSL 대입 변환). 결과가 하나면
    // 모든 출력 성분에 퍼진다(HLSL 스칼라 대입).
    Array<PlumeIrValue> converted(allocator_);
    if (!converted.TryResize(outTypes.Size())) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    for (usize index = 0; index < outTypes.Size(); ++index) {
        const PlumeIrValue value = results[results.Size() == 1 ? 0 : index];
        converted[index] = ConvertComponent(value, outTypes[index]);
    }

    return MakeValue(outputType, converted.View());
}

uint32 PlumeScriptTranslator::OpElementwise(const PlumeOpLowering& lowering,
                                            Span<const uint32> inputs, PlumeTypeId outputType,
                                            Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    const usize count = outTypes.Size();
    Array<PlumeIrValue> operands(allocator_);
    if (!OpOperands(inputs, count, node, pin, operands)) {
        return ErrorValue();
    }

    PlumeOpDomainForms forms;
    switch (lowering.form) {
    case PlumeOpForm::Fold:
    case PlumeOpForm::Map:
    case PlumeOpForm::ConstantLeft:
        forms.real = lowering.floatOp != PlumeVmOp::Done;
        forms.integer = lowering.intOp != PlumeVmOp::Done;
        forms.boolean = lowering.boolOp != PlumeVmOp::Done;
        break;
    case PlumeOpForm::MultiplyAdd:
    case PlumeOpForm::Modulo:
    case PlumeOpForm::Random:
        forms.integer = true;
        break;
    case PlumeOpForm::LogicEqual:
        forms.real = false;
        forms.boolean = true;
        break;
    default:
        break;
    }

    PlumeIrType domain = PlumeIrType::Float;
    if (!OpDomain(inputs, operands, count, forms, outTypes[0], node, pin, domain)) {
        return ErrorValue();
    }

    const bool integer = domain == PlumeIrType::Int;
    const PlumeVmOp vmOp = OpsFormOp(lowering, domain);
    const usize arity = inputs.Size();
    Array<PlumeIrValue> results(allocator_);
    if (!results.TryResize(count)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    // Angle·InverseAngle의 주기 배율은 같은 주기 값이면 한 번만 낸다(스칼라 주기가 퍼질 때).
    PlumeIrValue lastPeriod;
    PlumeIrValue lastFactor;
    for (usize index = 0; index < count; ++index) {
        PlumeIrValue args[OpsTernaryInputs] = {};
        for (usize input = 0; input < arity && input < OpsTernaryInputs; ++input) {
            args[input] = operands[input * count + index];
        }

        PlumeIrValue result;
        switch (lowering.form) {
        case PlumeOpForm::Fold:
            result = operands[index];
            for (usize input = 1; input < arity; ++input) {
                const PlumeIrValue pair[] = {result, operands[input * count + index]};
                result = builder_.Compute(vmOp, pair);
            }

            break;
        case PlumeOpForm::Map:
        case PlumeOpForm::Random:
            if (lowering.form == PlumeOpForm::Random) {
                const PlumeIrValue single[] = {args[0]};
                result = builder_.Compute(integer ? PlumeVmOp::RandomI : PlumeVmOp::Random, single);
            } else {
                result = builder_.Compute(vmOp, Span<const PlumeIrValue>(args, arity));
            }

            break;
        case PlumeOpForm::ConstantLeft: {
            const PlumeIrValue left =
                integer ? builder_.ConstantInt(static_cast<int32>(lowering.constant))
                        : builder_.ConstantFloat(lowering.constant);
            const PlumeIrValue pair[] = {left, args[0]};
            result = builder_.Compute(vmOp, pair);
            break;
        }
        case PlumeOpForm::ScaleInput: {
            const PlumeIrValue pair[] = {builder_.ConstantFloat(lowering.constant), args[0]};
            result = builder_.Compute(PlumeVmOp::Mul, pair);
            if (lowering.floatOp != PlumeVmOp::Done) {
                const PlumeIrValue single[] = {result};
                result = builder_.Compute(lowering.floatOp, single);
            }

            break;
        }
        case PlumeOpForm::Inverse:
        case PlumeOpForm::InverseAngle: {
            // InverseAngle의 마지막 입력은 주기다.
            const usize core = lowering.form == PlumeOpForm::InverseAngle ? arity - 1 : arity;
            if (lowering.clampUnit) {
                const PlumeIrValue clampArgs[] = {args[0], builder_.ConstantFloat(OpsUnitLow),
                                                  builder_.ConstantFloat(OpsUnitHigh)};
                args[0] = builder_.Compute(PlumeVmOp::Clamp, clampArgs);
            }

            result = builder_.Compute(lowering.floatOp, Span<const PlumeIrValue>(args, core));
            if (lowering.form == PlumeOpForm::InverseAngle) {
                const PlumeIrValue period = operands[core * count + index];
                if (period != lastPeriod) {
                    const PlumeIrValue pair[] = {period, builder_.ConstantFloat(lowering.constant)};
                    lastFactor = builder_.Compute(PlumeVmOp::Div, pair);
                    lastPeriod = period;
                }

                const PlumeIrValue scale[] = {result, lastFactor};
                result = builder_.Compute(PlumeVmOp::Mul, scale);
            } else if (lowering.constant != 0.0f) {
                const PlumeIrValue scale[] = {builder_.ConstantFloat(lowering.constant), result};
                result = builder_.Compute(PlumeVmOp::Mul, scale);
            }

            break;
        }
        case PlumeOpForm::Angle: {
            if (args[1] != lastPeriod) {
                const PlumeIrValue pair[] = {builder_.ConstantFloat(lowering.constant), args[1]};
                lastFactor = builder_.Compute(PlumeVmOp::Div, pair);
                lastPeriod = args[1];
            }

            const PlumeIrValue scale[] = {args[0], lastFactor};
            const PlumeIrValue angle[] = {builder_.Compute(PlumeVmOp::Mul, scale)};
            result = builder_.Compute(lowering.floatOp, angle);
            break;
        }
        case PlumeOpForm::MultiplyAdd:
            if (integer) {
                const PlumeIrValue product[] = {args[0], args[1]};
                const PlumeIrValue sum[] = {builder_.Compute(PlumeVmOp::MulI, product), args[2]};
                result = builder_.Compute(PlumeVmOp::AddI, sum);
            } else {
                result = builder_.Compute(PlumeVmOp::Mad, Span<const PlumeIrValue>(args, arity));
            }

            break;
        case PlumeOpForm::Modulo:
            if (integer) {
                // UE ModuloPrecise 정수 판: x − y × (x / y).
                const PlumeIrValue quotientArgs[] = {args[0], args[1]};
                const PlumeIrValue productArgs[] = {
                    args[1], builder_.Compute(PlumeVmOp::DivI, quotientArgs)};
                const PlumeIrValue differenceArgs[] = {
                    args[0], builder_.Compute(PlumeVmOp::MulI, productArgs)};
                result = builder_.Compute(PlumeVmOp::SubI, differenceArgs);
            } else {
                const PlumeIrValue pair[] = {args[0], args[1]};
                result = builder_.Compute(PlumeVmOp::Fmod, pair);
            }

            break;
        case PlumeOpForm::LogicEqual: {
            const PlumeIrValue pair[] = {args[0], args[1]};
            const PlumeIrValue differ[] = {builder_.Compute(PlumeVmOp::LogicXor, pair)};
            result = builder_.Compute(PlumeVmOp::LogicNot, differ);
            break;
        }
        default:
            Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
            return ErrorValue();
        }

        results[index] = result;
    }

    return OpResult(outputType, outTypes.View(), results);
}

uint32 PlumeScriptTranslator::OpConstant(const PlumeOpLowering& lowering, PlumeTypeId outputType,
                                         Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    Array<PlumeIrValue> results(allocator_);
    PlumeIrValue value = lowering.form == PlumeOpForm::ExecIndex
                             ? builder_.ExecIndex()
                             : builder_.ConstantFloat(lowering.constant);
    // link 문맥의 보간 계수는 자리 값이다(UE HackSpawnInterp — 08.18.3절, None 문맥은 1).
    if (request_.spawnLink != PlumeSpawnLink::None &&
        lowering.name == PlumeSpawnInterpolationOpName) {
        const uint32 slot = LinkSlotValue(PlumeLinkSlot::SpawnInterp);
        if (values_[slot].IsError()) {
            return slot;
        }

        value = Components(slot)[0];
    }

    if (!results.TryPushBack(value)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return OpResult(outputType, outTypes.View(), results);
}

PlumeIrValue PlumeScriptTranslator::OpDot(Span<const PlumeIrValue> a, Span<const PlumeIrValue> b,
                                          bool integer) noexcept {
    // k 순서로 d = a0 × b0, d = ak × bk + d(7.12절 mad는 반올림 두 번 — mul 뒤 add와 같은 값).
    const PlumeIrValue first[] = {a[0], b[0]};
    PlumeIrValue sum = builder_.Compute(integer ? PlumeVmOp::MulI : PlumeVmOp::Mul, first);
    for (usize index = 1; index < a.Size() && index < b.Size(); ++index) {
        if (integer) {
            const PlumeIrValue product[] = {a[index], b[index]};
            const PlumeIrValue add[] = {builder_.Compute(PlumeVmOp::MulI, product), sum};
            sum = builder_.Compute(PlumeVmOp::AddI, add);
        } else {
            const PlumeIrValue mad[] = {a[index], b[index], sum};
            sum = builder_.Compute(PlumeVmOp::Mad, mad);
        }
    }

    return sum;
}

uint32 PlumeScriptTranslator::OpReduce(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                                       PlumeTypeId outputType, Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    // 입력끼리 맞춘다(성분 하나는 퍼짐). DistancePos 입력은 position 고정이다.
    const usize width = OpWidth(inputs);
    if (outOfMemory_) {
        // Components가 할당 실패로 빈 Span을 냈다 — 번역은 OutOfMemory로 끝난다.
        return ErrorValue();
    }

    if (width == 0) {
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    Array<PlumeIrValue> operands(allocator_);
    if (!OpOperands(inputs, width, node, pin, operands)) {
        return ErrorValue();
    }

    if (lowering.form == PlumeOpForm::Noise && width > OpsNoiseMaxDimensions) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[inputs[0]].type);
        return ErrorValue();
    }

    PlumeOpDomainForms forms;
    forms.integer = lowering.form == PlumeOpForm::Dot;
    PlumeIrType domain = PlumeIrType::Float;
    if (!OpDomain(inputs, operands, width, forms, outTypes[0], node, pin, domain)) {
        return ErrorValue();
    }

    const bool integer = domain == PlumeIrType::Int;
    const Span<const PlumeIrValue> a(operands.Data(), width);
    Array<PlumeIrValue> results(allocator_);
    PlumeIrValue scalar;
    switch (lowering.form) {
    case PlumeOpForm::Noise: {
        constexpr PlumeVmOp noiseOps[] = {PlumeVmOp::Noise, PlumeVmOp::Noise2D, PlumeVmOp::Noise3D};
        scalar = builder_.Compute(noiseOps[width - 1], a);
        break;
    }
    case PlumeOpForm::Dot:
        scalar = OpDot(a, Span<const PlumeIrValue>(operands.Data() + width, width), integer);
        break;
    case PlumeOpForm::Length: {
        const PlumeIrValue squared[] = {OpDot(a, a, false)};
        scalar = builder_.Compute(PlumeVmOp::Sqrt, squared);
        break;
    }
    case PlumeOpForm::Distance: {
        Array<PlumeIrValue> difference(allocator_);
        if (!difference.TryResize(width)) {
            outOfMemory_ = true;
            return ErrorValue();
        }

        for (usize index = 0; index < width; ++index) {
            const PlumeIrValue pair[] = {operands[index], operands[width + index]};
            difference[index] = builder_.Compute(PlumeVmOp::Sub, pair);
        }

        const PlumeIrValue squared[] = {OpDot(difference.View(), difference.View(), false)};
        scalar = builder_.Compute(PlumeVmOp::Sqrt, squared);
        break;
    }
    case PlumeOpForm::Normalize: {
        // HLSL normalize 전개: a × rsqrt(dot(a, a)). 출력은 입력과 같은 성분 수다.
        if (width != 1 && width != outTypes.Size()) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[0]].type);
            return ErrorValue();
        }

        const PlumeIrValue squared[] = {OpDot(a, a, false)};
        const PlumeIrValue inverse = builder_.Compute(PlumeVmOp::Rsq, squared);
        if (!results.TryResize(width)) {
            outOfMemory_ = true;
            return ErrorValue();
        }

        for (usize index = 0; index < width; ++index) {
            const PlumeIrValue pair[] = {operands[index], inverse};
            results[index] = builder_.Compute(PlumeVmOp::Mul, pair);
        }

        return OpResult(outputType, outTypes.View(), results);
    }
    default:
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    if (!results.TryPushBack(scalar)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return OpResult(outputType, outTypes.View(), results);
}

uint32 PlumeScriptTranslator::OpCompare(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                                        PlumeTypeId outputType, Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    // 비교 연산은 더한 입력을 받지 않는다(연산 표) — 입력이 둘이 아니면 결함이다.
    const usize width = OpWidth(inputs);
    if (outOfMemory_) {
        // Components가 할당 실패로 빈 Span을 냈다 — 번역은 OutOfMemory로 끝난다.
        return ErrorValue();
    }

    if (width == 0 || inputs.Size() != OpsBinaryInputs) {
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    Array<PlumeIrValue> operands(allocator_);
    if (!OpOperands(inputs, width, node, pin, operands)) {
        return ErrorValue();
    }

    PlumeOpDomainForms forms;
    forms.real = lowering.floatOp != PlumeVmOp::Done;
    forms.integer = lowering.intOp != PlumeVmOp::Done;
    PlumeIrType domain = PlumeIrType::Float;
    // 비교 결과는 Bool이라 정수 꼴은 입력만 본다.
    if (!OpDomain(inputs, operands, width, forms, PlumeIrType::Bool, node, pin, domain)) {
        return ErrorValue();
    }

    const PlumeVmOp vmOp = OpsFormOp(lowering, domain);
    PlumeIrValue combined;
    for (usize index = 0; index < width; ++index) {
        const PlumeIrValue pair[] = {operands[index], operands[width + index]};
        const PlumeIrValue compared = builder_.Compute(vmOp, pair);
        if (index == 0) {
            combined = compared;
            continue;
        }

        // UE NiagaraAll(logic_and)·NiagaraAny(logic_or)다.
        const PlumeIrValue fold[] = {combined, compared};
        combined = builder_.Compute(lowering.boolOp, fold);
    }

    Array<PlumeIrValue> results(allocator_);
    if (!results.TryPushBack(combined)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return OpResult(outputType, outTypes.View(), results);
}

FrontSeedCounter PlumeScriptTranslator::NextSeedCounter() noexcept {
    if (seedCounter_.dynamic) {
        const PlumeIrValue add[] = {seedCounter_.value, builder_.ConstantInt(OpsSeedCounterStep)};
        seedCounter_.value = builder_.Compute(PlumeVmOp::AddI, add);
    } else {
        seedCounter_.constant += OpsSeedCounterStep;
    }

    return seedCounter_;
}

PlumeIrValue PlumeScriptTranslator::SeedCounterValue(const FrontSeedCounter& counter) noexcept {
    return counter.dynamic ? counter.value : builder_.ConstantInt(counter.constant);
}

void PlumeScriptTranslator::OpRand(PlumeIrValue seed1, PlumeIrValue seed2, PlumeIrValue seed3,
                                   const FrontSeedCounter& counter, usize width,
                                   PlumeIrValue (&out)[4]) noexcept {
    const PlumeIrValue multiplier = builder_.ConstantInt(OpsRandMultiplier);
    const PlumeIrValue increment = builder_.ConstantInt(OpsRandIncrement);
    const auto lcg = [&](PlumeIrValue seed) {
        const PlumeIrValue product[] = {seed, multiplier};
        const PlumeIrValue sum[] = {builder_.Compute(PlumeVmOp::MulI, product), increment};
        return builder_.Compute(PlumeVmOp::AddI, sum);
    };

    // v += a × b 한 걸음이다.
    const auto step = [&](PlumeIrValue v, PlumeIrValue a, PlumeIrValue b) {
        const PlumeIrValue product[] = {a, b};
        const PlumeIrValue sum[] = {v, builder_.Compute(PlumeVmOp::MulI, product)};
        return builder_.Compute(PlumeVmOp::AddI, sum);
    };

    PlumeIrValue v[OpsRand4Width] = {};
    usize lanes = OpsRand3Width;
    if (width <= OpsRand3Width) {
        // rand3: int3(s1, s2, s4 | (s3 << 16)) × 1664525 + 1013904223, s4는 호출 번호.
        const PlumeIrValue shift[] = {seed3, builder_.ConstantInt(OpsRandSeedShift)};
        const PlumeIrValue merge[] = {SeedCounterValue(counter),
                                      builder_.Compute(PlumeVmOp::BitLShift, shift)};
        v[0] = lcg(seed1);
        v[1] = lcg(seed2);
        v[2] = lcg(builder_.Compute(PlumeVmOp::BitOr, merge));
        for (usize round = 0; round < OpsRandRounds; ++round) {
            v[0] = step(v[0], v[1], v[2]);
            v[1] = step(v[1], v[2], v[0]);
            v[2] = step(v[2], v[0], v[1]);
        }
    } else {
        // rand4: int4(s4, s1, s2, s3) × 1664525 + 1013904223(s4 항은 컴파일 때 감김 계산).
        lanes = OpsRand4Width;
        // 실행 값 번호(코드 if 뒤 — PU4d4d)는 같은 식을 IR로 계산한다.
        v[0] = counter.dynamic
                   ? lcg(counter.value)
                   : builder_.ConstantInt(
                         VmIntAdd(VmIntMul(counter.constant, OpsRandMultiplier), OpsRandIncrement));
        v[1] = lcg(seed1);
        v[2] = lcg(seed2);
        v[3] = lcg(seed3);
        for (usize round = 0; round < OpsRandRounds; ++round) {
            v[0] = step(v[0], v[1], v[3]);
            v[1] = step(v[1], v[2], v[0]);
            v[2] = step(v[2], v[0], v[1]);
            v[3] = step(v[3], v[1], v[2]);
        }
    }

    // float((v >> 8) & 0xFFFFFF) / 16777216.
    for (usize lane = 0; lane < lanes; ++lane) {
        const PlumeIrValue shift[] = {v[lane], builder_.ConstantInt(OpsRandMantissaShift)};
        const PlumeIrValue mask[] = {builder_.Compute(PlumeVmOp::BitRShift, shift),
                                     builder_.ConstantInt(OpsRandMantissaMask)};
        const PlumeIrValue bits[] = {builder_.Compute(PlumeVmOp::BitAnd, mask)};
        const PlumeIrValue scale[] = {builder_.Compute(PlumeVmOp::I2F, bits),
                                      builder_.ConstantFloat(OpsMantissaScale)};
        out[lane] = builder_.Compute(PlumeVmOp::Mul, scale);
    }
}

uint32 PlumeScriptTranslator::OpSeededRandom(const PlumeOpLowering& lowering,
                                             Span<const uint32> inputs, PlumeTypeId outputType,
                                             Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    // 입력: X, Seed 1, Seed 2, Seed 3(seed는 int 핀).
    constexpr usize seededInputs = 4;
    if (inputs.Size() != seededInputs) {
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    PlumeIrValue seeds[OpsTernaryInputs] = {};
    for (usize seed = 0; seed < OpsTernaryInputs; ++seed) {
        const Span<const PlumeIrValue> parts = Components(inputs[seed + 1]);
        if (outOfMemory_) {
            return ErrorValue();
        }

        if (parts.Size() != 1 || builder_.TypeOf(parts[0]) != PlumeIrType::Int) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[seed + 1]].type);
            return ErrorValue();
        }

        seeds[seed] = parts[0];
    }

    Array<PlumeIrValue> x(allocator_);
    {
        const Span<const PlumeIrValue> parts = Components(inputs[0]);
        if (outOfMemory_) {
            return ErrorValue();
        }

        if (!x.TryAppend(parts)) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    const usize width = x.Size();
    bool integer = width == 1 && builder_.TypeOf(x[0]) == PlumeIrType::Int;
    for (const PlumeIrValue part : x) {
        const PlumeIrType type = builder_.TypeOf(part);
        if (type == PlumeIrType::Bool || (!integer && type != PlumeIrType::Float)) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[0]].type);
            return ErrorValue();
        }
    }

    if (width == 0 || width > OpsRand4Width) {
        // UE rand(float4x4 …)는 없다.
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[inputs[0]].type);
        return ErrorValue();
    }

    // UE RandomCounterDeterministic: 호출마다 1부터 늘어난다(낮추기 순서 — PUD60).
    const FrontSeedCounter counter = NextSeedCounter();
    PlumeIrValue random[OpsRand4Width] = {};
    OpRand(seeds[0], seeds[1], seeds[2], counter, integer ? 1 : width, random);

    Array<PlumeIrValue> results(allocator_);
    if (!results.TryResize(integer ? 1 : width)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    if (integer) {
        // SeededRand(int): int(r × (x + 1)) — [0, x]. SeededRand Integer: rand(x − 1, …) — [0, x).
        PlumeIrValue range = x[0];
        if (lowering.index == PlumeSeededPlain) {
            const PlumeIrValue add[] = {x[0], builder_.ConstantInt(1)};
            range = builder_.Compute(PlumeVmOp::AddI, add);
        }

        const PlumeIrValue toFloat[] = {range};
        const PlumeIrValue scale[] = {random[0], builder_.Compute(PlumeVmOp::I2F, toFloat)};
        const PlumeIrValue product[] = {builder_.Compute(PlumeVmOp::Mul, scale)};
        results[0] = builder_.Compute(PlumeVmOp::F2I, product);
    } else {
        for (usize index = 0; index < width; ++index) {
            const PlumeIrValue scale[] = {random[index], x[index]};
            results[index] = builder_.Compute(PlumeVmOp::Mul, scale);
        }
    }

    if (results.Size() != 1 && results.Size() != outTypes.Size()) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[inputs[0]].type);
        return ErrorValue();
    }

    return OpResult(outputType, outTypes.View(), results);
}

PlumeIrValue PlumeScriptTranslator::OpHashPair(PlumeIrValue a, PlumeIrValue b) noexcept {
    const auto binary = [&](PlumeVmOp op, PlumeIrValue left, PlumeIrValue right) {
        const PlumeIrValue pair[] = {left, right};
        return builder_.Compute(op, pair);
    };

    const auto constant = [&](int32 value) { return builder_.ConstantInt(value); };

    // UE hash_single: x = (a ^ 61) ^ (a >> 16); x += x << 3; x ^= x >> 4; x *= 0x27d4eb2d;
    // x ^= x >> 15.
    const auto single = [&](PlumeIrValue value) {
        PlumeIrValue x =
            binary(PlumeVmOp::BitXor, binary(PlumeVmOp::BitXor, value, constant(OpsHashXor)),
                   binary(PlumeVmOp::BitRShift, value, constant(OpsHashShiftHigh)));
        x = binary(PlumeVmOp::AddI, x, binary(PlumeVmOp::BitLShift, x, constant(OpsHashShiftAdd)));
        x = binary(PlumeVmOp::BitXor, x,
                   binary(PlumeVmOp::BitRShift, x, constant(OpsHashShiftMix)));
        x = binary(PlumeVmOp::MulI, x, constant(OpsHashMultiplier));
        return binary(PlumeVmOp::BitXor, x,
                      binary(PlumeVmOp::BitRShift, x, constant(OpsHashShiftFinal)));
    };

    // UE hash(a, b) = hash_single(a) ^ hash_single(b * 31).
    return binary(PlumeVmOp::BitXor, single(a),
                  single(binary(PlumeVmOp::MulI, b, constant(OpsHashSecondMultiplier))));
}

uint32 PlumeScriptTranslator::OpHash(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                                     PlumeTypeId outputType, Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    // 입력은 int 핀이다(더한 입력도 int).
    Array<PlumeIrValue> values(allocator_);
    for (const uint32 input : inputs) {
        const Span<const PlumeIrValue> parts = Components(input);
        if (outOfMemory_) {
            return ErrorValue();
        }

        if (parts.Size() != 1 || builder_.TypeOf(parts[0]) != PlumeIrType::Int) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[input].type);
            return ErrorValue();
        }

        if (!values.TryPushBack(parts[0])) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    if (values.Size() < OpsBinaryInputs) {
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    // float((h & 0xFFFFFF)) / 16777216(UE hash_float).
    const auto toFloat = [&](PlumeIrValue hash) {
        const PlumeIrValue mask[] = {hash, builder_.ConstantInt(OpsRandMantissaMask)};
        const PlumeIrValue bits[] = {builder_.Compute(PlumeVmOp::BitAnd, mask)};
        const PlumeIrValue scale[] = {builder_.Compute(PlumeVmOp::I2F, bits),
                                      builder_.ConstantFloat(OpsMantissaScale)};
        return builder_.Compute(PlumeVmOp::Mul, scale);
    };

    PlumeIrValue result = OpHashPair(values[0], values[1]);
    if (lowering.form == PlumeOpForm::HashFloat) {
        result = toFloat(result);
    }

    for (usize index = OpsBinaryInputs; index < values.Size(); ++index) {
        if (lowering.form == PlumeOpForm::HashInteger) {
            // UE hash(hash(A, B), C).
            result = OpHashPair(result, values[index]);
            continue;
        }

        // UE float 판 hash_float(f, b) = hash(int(f × 16777216), b)의 24 bit.
        const PlumeIrValue scale[] = {result, builder_.ConstantFloat(OpsMantissaRange)};
        const PlumeIrValue scaled[] = {builder_.Compute(PlumeVmOp::Mul, scale)};
        result = toFloat(OpHashPair(builder_.Compute(PlumeVmOp::F2I, scaled), values[index]));
    }

    Array<PlumeIrValue> results(allocator_);
    if (!results.TryPushBack(result)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    return OpResult(outputType, outTypes.View(), results);
}

uint32 PlumeScriptTranslator::OpMatrix(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                                       PlumeTypeId outputType, Guid node, Name pin) noexcept {
    Array<PlumeIrType> outTypes(allocator_);
    if (!OpOutputComponents(outputType, node, pin, outTypes)) {
        return ErrorValue();
    }

    // 입력은 고정 타입 핀이다(행렬 16·vec4 4·position·vec3 3 성분, 모두 Float).
    Array<PlumeIrValue> operands(allocator_);
    Array<usize> offsets(allocator_);
    for (const uint32 input : inputs) {
        const Span<const PlumeIrValue> parts = Components(input);
        if (outOfMemory_) {
            return ErrorValue();
        }

        for (const PlumeIrValue part : parts) {
            if (builder_.TypeOf(part) != PlumeIrType::Float) {
                ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                           values_[input].type);
                return ErrorValue();
            }
        }

        if (!offsets.TryPushBack(operands.Size()) || !operands.TryAppend(parts)) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    if (!offsets.TryPushBack(operands.Size())) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    // 입력 i의 성분 수가 expected인지 본다.
    const auto sized = [&](usize input, usize expected) {
        return input + 1 < offsets.Size() && offsets[input + 1] - offsets[input] == expected;
    };

    const auto at = [&](usize input, usize component) {
        return operands[offsets[input] + component];
    };

    const auto mul = [&](PlumeIrValue a, PlumeIrValue b) {
        const PlumeIrValue pair[] = {a, b};
        return builder_.Compute(PlumeVmOp::Mul, pair);
    };

    const auto mad = [&](PlumeIrValue a, PlumeIrValue b, PlumeIrValue c) {
        const PlumeIrValue triple[] = {a, b, c};
        return builder_.Compute(PlumeVmOp::Mad, triple);
    };

    // 모양 검사: 입력 성분 수와 결과 성분 수가 출력 타입과 맞아야 한다.
    bool shaped = false;
    usize resultSize = 0;
    switch (lowering.form) {
    case PlumeOpForm::Transpose:
        shaped = sized(0, OpsMatrixComponents);
        resultSize = OpsMatrixComponents;
        break;
    case PlumeOpForm::Row:
        shaped = sized(0, OpsMatrixComponents) && lowering.index < OpsMatrixSide;
        resultSize = OpsMatrixSide;
        break;
    case PlumeOpForm::MatrixMultiply:
        shaped = !inputs.IsEmpty();
        for (usize input = 0; input < inputs.Size(); ++input) {
            shaped = shaped && sized(input, OpsMatrixComponents);
        }

        resultSize = OpsMatrixComponents;
        break;
    case PlumeOpForm::MatrixVector:
        shaped = sized(0, OpsMatrixComponents) && sized(1, OpsMatrixSide);
        resultSize = OpsMatrixSide;
        break;
    case PlumeOpForm::TransformPosition:
    case PlumeOpForm::TransformVector:
        shaped = sized(0, OpsMatrixComponents) && sized(1, OpsVector3);
        resultSize = OpsVector3;
        break;
    case PlumeOpForm::Cross:
        shaped = sized(0, OpsVector3) && sized(1, OpsVector3);
        resultSize = OpsVector3;
        break;
    default:
        Report(PlumeCompileMessageCode::InternalError, node, pin, lowering.name);
        return ErrorValue();
    }

    if (!shaped || resultSize != outTypes.Size()) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin, outputType);
        return ErrorValue();
    }

    Array<PlumeIrValue> results(allocator_);
    Array<PlumeIrValue> next(allocator_);
    if (!results.TryResize(resultSize) || !next.TryResize(resultSize)) {
        outOfMemory_ = true;
        return ErrorValue();
    }

    switch (lowering.form) {
    case PlumeOpForm::Transpose:
        for (usize row = 0; row < OpsMatrixSide; ++row) {
            for (usize column = 0; column < OpsMatrixSide; ++column) {
                results[row * OpsMatrixSide + column] = at(0, column * OpsMatrixSide + row);
            }
        }

        break;
    case PlumeOpForm::Row:
        for (usize column = 0; column < OpsMatrixSide; ++column) {
            results[column] = at(0, lowering.index * OpsMatrixSide + column);
        }

        break;
    case PlumeOpForm::MatrixMultiply:
        // 왼쪽부터 mul(mul(A, B), C): C[i][j] = Σk A[i][k] × B[k][j].
        for (usize index = 0; index < OpsMatrixComponents; ++index) {
            results[index] = at(0, index);
        }

        for (usize input = 1; input < inputs.Size(); ++input) {
            for (usize row = 0; row < OpsMatrixSide; ++row) {
                for (usize column = 0; column < OpsMatrixSide; ++column) {
                    PlumeIrValue sum = mul(results[row * OpsMatrixSide], at(input, column));
                    for (usize k = 1; k < OpsMatrixSide; ++k) {
                        sum = mad(results[row * OpsMatrixSide + k],
                                  at(input, k * OpsMatrixSide + column), sum);
                    }

                    next[row * OpsMatrixSide + column] = sum;
                }
            }

            for (usize index = 0; index < OpsMatrixComponents; ++index) {
                results[index] = next[index];
            }
        }

        break;
    case PlumeOpForm::MatrixVector:
        // HLSL mul(V, M) — 행 벡터: R[j] = Σk V[k] × M[k][j].
        for (usize column = 0; column < OpsMatrixSide; ++column) {
            PlumeIrValue sum = mul(at(1, 0), at(0, column));
            for (usize k = 1; k < OpsMatrixSide; ++k) {
                sum = mad(at(1, k), at(0, k * OpsMatrixSide + column), sum);
            }

            results[column] = sum;
        }

        break;
    case PlumeOpForm::TransformPosition:
    case PlumeOpForm::TransformVector:
        // mul(float4(V, w), M).xyz: w = 1이면 4행을 더하고, w = 0 항은 내지 않는다(6.12.5절).
        for (usize column = 0; column < OpsVector3; ++column) {
            PlumeIrValue sum = mul(at(1, 0), at(0, column));
            for (usize k = 1; k < OpsTransformRows; ++k) {
                sum = mad(at(1, k), at(0, k * OpsMatrixSide + column), sum);
            }

            if (lowering.form == PlumeOpForm::TransformPosition) {
                const PlumeIrValue pair[] = {sum, at(0, OpsTransformRows * OpsMatrixSide + column)};
                sum = builder_.Compute(PlumeVmOp::Add, pair);
            }

            results[column] = sum;
        }

        break;
    default:
        // Cross: (a.y b.z − a.z b.y, a.z b.x − a.x b.z, a.x b.y − a.y b.x).
        for (usize axis = 0; axis < OpsVector3; ++axis) {
            const usize first = (axis + 1) % OpsVector3;
            const usize second = (axis + 2) % OpsVector3;
            const PlumeIrValue pair[] = {mul(at(0, first), at(1, second)),
                                         mul(at(0, second), at(1, first))};
            results[axis] = builder_.Compute(PlumeVmOp::Sub, pair);
        }

        break;
    }

    return OpResult(outputType, outTypes.View(), results);
}

} // namespace rocks::plume_compiler_detail
