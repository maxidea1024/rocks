#include "PlumeScriptTranslator.h"

#include <Core/Text/StringBuilder.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeConvertConnection.generated.h>
#include <PlumeSchema/PlumeConvertNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpTable.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeStaticSwitchNodeProperties.generated.h>
#include <PlumeSchema/PlumeStaticSwitchType.h>

// 단계 스크립트 번역기의 노드 낮추기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절
// 노드 규칙). 모든 낮추기는 먼저 필요한 근원을 확인(Require — 아직이면 false)하고, 그 뒤에만 값을
// 만든다.
namespace rocks::plume_compiler_detail {

namespace {

constexpr StringView NodeAddOp = "Numeric::Add";
constexpr StringView NodeSubtractOp = "Numeric::Subtract";
constexpr StringView NodeMulOp = "Numeric::Mul";

// 사용 선택(입자 단계)·대상 선택(CPU VM)이 고르는 경우 번호다(경우 이름 표의 첫 칸).
constexpr uint32 NodeParticleUsageCase = 0;
constexpr uint32 NodeCpuTargetCase = 0;

// UE OrderedNumericTypes다(Largest·Smallest 정렬 순서).
constexpr PlumeTypeId NodeOrderedNumerics[] = {
    PlumeTypes::Int,  PlumeTypes::Float, PlumeTypes::Vec2,     PlumeTypes::Vec3,
    PlumeTypes::Vec4, PlumeTypes::Color, PlumeTypes::Position, PlumeTypes::Quat};

int32 NodeNumericOrder(PlumeTypeId type) noexcept {
    for (usize index = 0; index < sizeof(NodeOrderedNumerics) / sizeof(NodeOrderedNumerics[0]);
         ++index) {
        if (NodeOrderedNumerics[index] == type) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// UE FloatStructs다(Scalar 규칙의 float 쪽 — half는 없다).
constexpr PlumeTypeId NodeFloatStructs[] = {
    PlumeTypes::Float, PlumeTypes::Vec2,     PlumeTypes::Vec3, PlumeTypes::Vec4,
    PlumeTypes::Color, PlumeTypes::Position, PlumeTypes::Quat};

// If·Select bool의 경우 수(참·거짓)다. StaticSwitch caseCount 기본값도 같다(UE 기본 bool).
constexpr usize NodeTwoCases = 2;

bool NodeIsFloatStruct(PlumeTypeId type) noexcept {
    for (const PlumeTypeId entry : NodeFloatStructs) {
        if (entry == type) {
            return true;
        }
    }

    return false;
}

// UE FNiagaraTypeDefinition::GetNumericOutputType다. 정할 수 없으면 genericNumeric이다.
PlumeTypeId NodeNumericOutputType(Span<const PlumeTypeId> types,
                                  PlumeNumericOutputTypeSelection mode) noexcept {
    if (types.IsEmpty() || mode == PlumeNumericOutputTypeSelection::None ||
        mode == PlumeNumericOutputTypeSelection::Custom) {
        return PlumeTypes::GenericNumeric;
    }

    if (mode == PlumeNumericOutputTypeSelection::Scalar) {
        bool floats = false;
        bool ints = false;
        bool bools = false;
        for (const PlumeTypeId type : types) {
            floats = floats || NodeIsFloatStruct(type);
            ints = ints || type == PlumeTypes::Int;
            bools = bools || type == PlumeTypes::Bool;
        }

        if (floats) {
            return PlumeTypes::Float;
        }

        if (ints) {
            return PlumeTypes::Int;
        }

        if (bools) {
            return PlumeTypes::Bool;
        }
    }

    PlumeTypeId chosen = types[0];
    for (const PlumeTypeId type : types) {
        if (type == PlumeTypes::GenericNumeric) {
            return PlumeTypes::GenericNumeric;
        }

        const int32 order = NodeNumericOrder(type);
        const int32 chosenOrder = NodeNumericOrder(chosen);
        // Largest는 정렬의 끝, 나머지(Smallest·Scalar가 못 정한 경우)는 앞이다(UE).
        const bool later = mode == PlumeNumericOutputTypeSelection::Largest ? order >= chosenOrder
                                                                            : order < chosenOrder;
        if (later) {
            chosen = type;
        }
    }

    return chosen;
}

// UE Add 입력 검사: 위치는 하나까지. Subtract: 위치는 둘까지.
constexpr uint32 NodeAddMaxPositions = 1;
constexpr uint32 NodeSubtractMaxPositions = 2;

uint32 NodeCountPositions(Span<const PlumeTypeId> types) noexcept {
    uint32 count = 0;
    for (const PlumeTypeId type : types) {
        count += type == PlumeTypes::Position ? 1u : 0u;
    }

    return count;
}

// 연산 입력 타입 검사다(UE InputTypeValidationFunction — 실패는 Warning이고 컴파일은 잇는다).
// 걸리면 code에 메시지 종류를 두고 true다. Mul은 위치를 받지 않는다(UE NoPositionTypeCheck).
bool NodeInputWarning(StringView op, Span<const PlumeTypeId> types,
                      PlumeCompileMessageCode& code) noexcept {
    const uint32 positions = NodeCountPositions(types);
    if (op == NodeAddOp && positions > NodeAddMaxPositions) {
        code = PlumeCompileMessageCode::AddPositions;
        return true;
    }

    if (op == NodeSubtractOp && positions > NodeSubtractMaxPositions) {
        code = PlumeCompileMessageCode::SubtractPositions;
        return true;
    }

    if (op == NodeMulOp && positions > 0) {
        code = PlumeCompileMessageCode::PositionOperand;
        return true;
    }

    return false;
}

// static 입력 모두의 접기다(UE StaticVariableResolveFunction — Add 합, Subtract 왼쪽부터 빼기,
// Mul 곱). int32 넘침은 2의 보수로 감는다(HLSL int와 같다).
int32 NodeFoldStatic(StringView op, Span<const int32> values) noexcept {
    uint32 result = values.IsEmpty() ? 0u : static_cast<uint32>(values[0]);
    for (usize index = 1; index < values.Size(); ++index) {
        const uint32 value = static_cast<uint32>(values[index]);
        if (op == NodeSubtractOp) {
            result -= value;
        } else if (op == NodeMulOp) {
            result *= value;
        } else {
            result += value;
        }
    }

    return static_cast<int32>(result);
}

// Custom 출력 타입이다(UE CustomNumericResolveFunction): Add는 위치가 있으면 위치, Subtract는 위치
// 하나면 위치·둘이면 vec3, 나머지는 Largest. 정할 수 없으면 genericNumeric이다.
PlumeTypeId NodeCustomNumericType(StringView op, Span<const PlumeTypeId> types) noexcept {
    const uint32 positions = NodeCountPositions(types);
    if (op == NodeAddOp && positions > 0) {
        return PlumeTypes::Position;
    }

    if (op == NodeSubtractOp && positions == 1) {
        return PlumeTypes::Position;
    }

    if (op == NodeSubtractOp && positions > 1) {
        return PlumeTypes::Vec3;
    }

    if (op == NodeAddOp || op == NodeSubtractOp) {
        return NodeNumericOutputType(types, PlumeNumericOutputTypeSelection::Largest);
    }

    return PlumeTypes::GenericNumeric;
}

// 내장 타입 성분 이름이다(UE 구조체 속성 이름 — FVector·FLinearColor·FQuat·FNiagaraID).
constexpr StringView NodeVectorComponents[] = {"X", "Y", "Z", "W"};
constexpr StringView NodeColorComponents[] = {"R", "G", "B", "A"};
constexpr StringView NodeIdComponents[] = {"Index", "AcquireTag"};
constexpr StringView NodeScalarComponent = "Value";

bool NodeFindIn(Span<const StringView> names, StringView name, usize count, uint32& out) noexcept {
    for (usize index = 0; index < count && index < names.Size(); ++index) {
        if (names[index] == name) {
            out = static_cast<uint32>(index);
            return true;
        }
    }

    return false;
}

// 성분 이름의 성분 번호(float → int32 → half 순서)다. 없으면 false.
bool NodeComponentIndex(PlumeTypeId type, StringView name, uint32& out) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    if (layout == nullptr || !layout->IsDataSetType()) {
        return false;
    }

    const usize count =
        layout->floatOffsets.Size() + layout->int32Offsets.Size() + layout->halfOffsets.Size();
    if (layout->typeClass == PlumeTypeClass::Struct) {
        // struct는 스칼라 성분의 이름이다(성분 순서 — float 성분, int32 성분).
        uint32 floatIndex = 0;
        uint32 intIndex = 0;
        for (const PlumeStructMember& member : PlumeTypeRegistry::StructMembers(type)) {
            const PlumeTypeLayout* memberLayout = PlumeTypeRegistry::Layout(member.type);
            if (memberLayout == nullptr) {
                return false;
            }

            const uint32 floats = static_cast<uint32>(memberLayout->floatOffsets.Size());
            const uint32 ints = static_cast<uint32>(memberLayout->int32Offsets.Size());
            if (member.name == name && floats + ints == 1) {
                out = floats == 1 ? floatIndex
                                  : static_cast<uint32>(layout->floatOffsets.Size()) + intIndex;
                return true;
            }

            floatIndex += floats;
            intIndex += ints;
        }

        return false;
    }

    if (count == 1) {
        out = 0;
        return name == NodeScalarComponent;
    }

    if (type == PlumeTypes::Color) {
        return NodeFindIn(Span<const StringView>(NodeColorComponents), name, count, out);
    }

    if (type == PlumeTypes::Id) {
        return NodeFindIn(Span<const StringView>(NodeIdComponents), name, count, out);
    }

    return NodeFindIn(Span<const StringView>(NodeVectorComponents), name, count, out);
}

} // namespace

bool PlumeScriptTranslator::LowerNode(uint32 node) noexcept {
    if (IsReroute(node)) {
        return LowerReroute(node);
    }

    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (!KindOf(node, kind)) {
        NameLease lease;
        return LowerUnsupported(node, NameText(graph_->nodes[node].type, lease));
    }

    switch (kind) {
    case PlumeNodeKind::Input:
        return LowerInput(node);
    case PlumeNodeKind::Output:
        return LowerOutput(node);
    case PlumeNodeKind::MapGet:
        return LowerMapGet(node);
    case PlumeNodeKind::MapSet:
        return LowerMapSet(node);
    case PlumeNodeKind::Select:
        return LowerSelect(node);
    case PlumeNodeKind::If:
        return LowerIf(node);
    case PlumeNodeKind::StaticSwitch:
        return LowerStaticSwitch(node);
    case PlumeNodeKind::UsageSelect:
        return PassCase(node, NodeParticleUsageCase, false);
    case PlumeNodeKind::TargetSelect:
        return PassCase(node, NodeCpuTargetCase, false);
    case PlumeNodeKind::Convert:
        return LowerConvert(node);
    case PlumeNodeKind::AutoConvert:
        return LowerAutoConvert(node);
    case PlumeNodeKind::Op:
        return LowerOp(node);
    default:
        break;
    }

    return LowerUnsupported(node, PlumeNodeTypeName(kind));
}

bool PlumeScriptTranslator::FailOutputs(uint32 node) noexcept {
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction == nodegraph::PinDirection::Output) {
            AddOutput(node, pin.key, ErrorValue());
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerUnsupported(uint32 node, StringView subject) noexcept {
    Report(PlumeCompileMessageCode::UnsupportedNode, graph_->nodes[node].id, Name(), subject);
    return FailOutputs(node);
}

bool PlumeScriptTranslator::LowerReroute(uint32 node) noexcept {
    if (!Require(node, inPin_)) {
        return false;
    }

    AddOutput(node, outPin_, InputValue(node, inPin_, PlumePinTypeRef{}));
    return true;
}

bool PlumeScriptTranslator::LowerInput(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = graph_->nodes[node];
    const nodegraph::PinDescriptor* output = FindPin(node, outputPin_);
    if (output == nullptr) {
        return true;
    }

    const PlumePinTypeRef type = PlumePinTypeOf(output->type);
    if (type.type == PlumeTypes::ParameterMap) {
        AddOutput(node, output->key, MakeMap(FrontNone));
        return true;
    }

    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeInputNodeProperties>::Schema());
    auto nameText =
        reader ? reader.Value().ReadText("name") : Result<StringView>::Failure(reader.Error());
    auto usage =
        reader ? reader.Value().ReadInteger("usage", 0) : Result<int64>::Failure(reader.Error());
    auto defaultBytes = reader ? reader.Value().ReadBytes("defaultValue")
                               : Result<Span<const uint8>>::Failure(reader.Error());
    auto name = nameText ? request_.registry.Names().TryFind(nameText.Value())
                         : Result<Name>::Failure(nameText.Error());
    if (!usage || !defaultBytes || !name) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, output->key,
               nameText ? nameText.Value() : StringView());
        AddOutput(node, output->key, ErrorValue());
        return true;
    }

    uint32 defaultValue = FrontNone;
    if (!defaultBytes.Value().IsEmpty()) {
        defaultValue = BytesValue(type, defaultBytes.Value(), graphNode.id, output->key);
    }

    uint32 value = FrontNone;
    if (type.isStatic) {
        int32 fallback = 0;
        StaticOf(defaultValue, fallback);
        value = MakeStatic(type.type, FindStatic(name.Value(), fallback));
    } else {
        switch (static_cast<PlumeInputUsage>(usage.Value())) {
        case PlumeInputUsage::Parameter:
            value = ReadParameter(name.Value(), type.type, FrontNone, defaultValue, graphNode.id,
                                  output->key);
            break;
        case PlumeInputUsage::SystemConstant:
            value = ReadExternal(nameText.Value(), type.type, graphNode.id, output->key);
            break;
        case PlumeInputUsage::Attribute:
            value = ReadAttribute(name.Value(), nameText.Value(), type.type, defaultValue,
                                  graphNode.id, output->key);
            break;
        default:
            Report(PlumeCompileMessageCode::UnsupportedFeature, graphNode.id, output->key,
                   nameText.Value());
            value = ErrorValue();
            break;
        }
    }

    AddOutput(node, output->key, value);
    return true;
}

bool PlumeScriptTranslator::LowerMapGet(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = graph_->nodes[node].id;
    const Span<const nodegraph::PinDescriptor> pins = Pins(node);
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    const bool mapFailed = values_[map].IsError();
    // 출력 k번째의 기본값 입력은 Source 밖 입력 k번째다(MapGet 핀 순서 — 6.11.3절).
    Array<Name> defaults(allocator_);
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction == nodegraph::PinDirection::Input && pin.key != sourcePin_ &&
            !defaults.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return true;
        }
    }

    usize outputIndex = 0;
    for (const nodegraph::PinDescriptor& pin : pins) {
        if (pin.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        uint32 defaultValue = FrontNone;
        if (outputIndex < defaults.Size()) {
            const Name defaultPin = defaults[outputIndex];
            const FrontSource source = ResolveSource(node, defaultPin);
            Span<const uint8> stored;
            bool valid = true;
            if (source.kind != FrontSource::Kind::Default ||
                FindStoredValue(node, defaultPin, stored, valid)) {
                defaultValue = InputValue(node, defaultPin, type);
            }
        }

        ++outputIndex;
        uint32 value = FrontNone;
        if (mapFailed) {
            value = ErrorValue();
        } else if (type.isStatic) {
            int32 fallback = 0;
            StaticOf(defaultValue, fallback);
            value = MakeStatic(type.type, FindStatic(pin.key, fallback));
        } else {
            value = ReadParameter(pin.key, type.type, values_[map].map, defaultValue, id, pin.key);
        }

        AddOutput(node, pin.key, value);
    }

    return true;
}

bool PlumeScriptTranslator::LowerMapSet(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = graph_->nodes[node].id;
    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (values_[map].IsError()) {
        AddOutput(node, destPin_, ErrorValue());
        return true;
    }

    uint32 head = values_[map].map;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input || pin.key == sourcePin_) {
            continue;
        }

        const PlumePinTypeRef type = PlumePinTypeOf(pin.type);
        if (type.isStatic) {
            ReportName(PlumeCompileMessageCode::UnsupportedFeature, id, pin.key, pin.key);
            continue;
        }

        head = WriteParameter(head, pin.key, InputValue(node, pin.key, type), id, pin.key);
    }

    AddOutput(node, destPin_, MakeMap(head));
    return true;
}

bool PlumeScriptTranslator::LowerOutput(uint32 node) noexcept {
    if (!Require(node, sourcePin_)) {
        return false;
    }

    const uint32 map =
        InputValue(node, sourcePin_, PlumePinTypeRef{PlumeTypes::ParameterMap, false});
    if (!values_[map].IsError()) {
        Commit(values_[map].map, graph_->nodes[node].id);
    }

    return true;
}

uint32 PlumeScriptTranslator::SelectValues(uint32 condition, uint32 whenTrue, uint32 whenFalse,
                                           PlumeTypeId type, Guid node, Name pin) noexcept {
    if (values_[condition].IsError() || values_[whenTrue].IsError() ||
        values_[whenFalse].IsError()) {
        return ErrorValue();
    }

    // static 값은 처음 쓸 때 성분을 만든다 — 셋 모두 만든 뒤에 Span을 잡는다.
    Components(condition);
    Components(whenTrue);
    Components(whenFalse);
    const Span<const PlumeIrValue> conditionParts = Components(condition);
    const Span<const PlumeIrValue> first = Components(whenTrue);
    const Span<const PlumeIrValue> second = Components(whenFalse);
    if (conditionParts.Size() != 1) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[condition].type);
        return ErrorValue();
    }

    if (first.Size() != second.Size()) {
        ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                   values_[whenFalse].type);
        return ErrorValue();
    }

    const PlumeIrValue mask = ConvertComponent(conditionParts[0], PlumeIrType::Bool);
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < first.Size(); ++index) {
        const PlumeIrValue operands[] = {
            mask, first[index], ConvertComponent(second[index], builder_.TypeOf(first[index]))};
        if (!components.TryPushBack(builder_.Compute(PlumeVmOp::Select, operands))) {
            outOfMemory_ = true;
            return ErrorValue();
        }
    }

    return MakeValue(type, components.View());
}

// 분기 노드 핀을 나눈다: 경우 입력(경우 바깥·출력 안 순서)·출력. selector·condition 핀은 뺀다.
bool PlumeScriptTranslator::CasePins(uint32 node, Array<Name>& caseInputs,
                                     Array<Name>& outputs) noexcept {
    caseInputs.Clear();
    outputs.Clear();
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        const bool control = pin.key == selectorPin_ || pin.key == conditionPin_;
        if (pin.direction == nodegraph::PinDirection::Output) {
            if (!outputs.TryPushBack(pin.key)) {
                outOfMemory_ = true;
                return false;
            }
        } else if (!control && !caseInputs.TryPushBack(pin.key)) {
            outOfMemory_ = true;
            return false;
        }
    }

    return outputs.IsEmpty() ? caseInputs.IsEmpty() : caseInputs.Size() % outputs.Size() == 0;
}

PlumeTypeId PlumeScriptTranslator::CaseOutputType(uint32 node, Span<const Name> caseInputs,
                                                  usize outputCount, usize output,
                                                  PlumeTypeId declared) noexcept {
    if (declared != PlumeTypes::GenericNumeric) {
        return declared;
    }

    // UE NumericResolutionByPins: 타입이 정해진 입력만 본다.
    Array<PlumeTypeId> types(allocator_);
    for (usize base = 0; base + output < caseInputs.Size(); base += outputCount) {
        const PlumeTypeId linked = LinkedType(node, caseInputs[base + output]);
        if (linked.IsValid() && !types.TryPushBack(linked)) {
            outOfMemory_ = true;
            return PlumeTypes::GenericNumeric;
        }
    }

    return NodeNumericOutputType(types.View(), PlumeNumericOutputTypeSelection::Largest);
}

bool PlumeScriptTranslator::PassCase(uint32 node, uint32 chosenCase, bool resolveGeneric) noexcept {
    const Guid id = graph_->nodes[node].id;
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs)) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const usize base = chosenCase * outputs.Size();
    if (base + outputs.Size() > caseInputs.Size()) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    for (usize index = 0; index < outputs.Size(); ++index) {
        if (!Require(node, caseInputs[base + index])) {
            return false;
        }
    }

    for (usize index = 0; index < outputs.Size(); ++index) {
        const nodegraph::PinDescriptor* output = FindPin(node, outputs[index]);
        const PlumePinTypeRef declared =
            output != nullptr ? PlumePinTypeOf(output->type) : PlumePinTypeRef{};
        if (declared.type != PlumeTypes::GenericNumeric) {
            AddOutput(node, outputs[index], InputValue(node, caseInputs[base + index], declared));
            continue;
        }

        const PlumeTypeId resolved =
            resolveGeneric
                ? CaseOutputType(node, caseInputs.View(), outputs.Size(), index, declared.type)
                : PlumeTypes::GenericNumeric;
        if (resolved == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[index], StringView());
            AddOutput(node, outputs[index], ErrorValue());
            continue;
        }

        const uint32 value = InputValue(node, caseInputs[base + index], declared);
        AddOutput(node, outputs[index], FitValue(value, resolved, id, outputs[index]));
    }

    return true;
}

bool PlumeScriptTranslator::CaseValues(PlumeTypeId selectorType, usize cases,
                                       Array<int32>& out) noexcept {
    out.Clear();
    if (selectorType == PlumeTypes::Bool) {
        // 첫 경우가 참이다(UE Select bool 순서 — 참, 거짓).
        if (cases != NodeTwoCases) {
            return false;
        }

        return out.TryPushBack(1) && out.TryPushBack(0);
    }

    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(selectorType);
    if (layout != nullptr && layout->typeClass == PlumeTypeClass::Enum) {
        // 숨긴 enum 값은 경우가 아니다(UE IsEnumIndexVisible).
        for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(selectorType)) {
            if (!value.hidden && !out.TryPushBack(value.value)) {
                outOfMemory_ = true;
                return false;
            }
        }

        return out.Size() == cases;
    }

    for (usize index = 0; index < cases; ++index) {
        if (!out.TryPushBack(static_cast<int32>(index))) {
            outOfMemory_ = true;
            return false;
        }
    }

    return true;
}

bool PlumeScriptTranslator::LowerSelect(uint32 node) noexcept {
    const Guid id = graph_->nodes[node].id;
    const nodegraph::PinDescriptor* selector = FindPin(node, selectorPin_);
    if (selector == nullptr) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        return FailOutputs(node);
    }

    // UE Select는 모든 경우를 컴파일한다(selector가 static이어도 VM select다).
    if (!RequireInputs(node)) {
        return false;
    }

    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    Array<int32> caseValues(allocator_);
    const PlumePinTypeRef selectorType = PlumePinTypeOf(selector->type);
    const bool shaped =
        CasePins(node, caseInputs, outputs) && !outputs.IsEmpty() &&
        CaseValues(selectorType.type, caseInputs.Size() / outputs.Size(), caseValues) &&
        !caseValues.IsEmpty();
    if (!shaped) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const bool boolSelector = selectorType.type == PlumeTypes::Bool;
    const usize cases = caseValues.Size();
    const uint32 selectorValue = InputValue(node, selectorPin_, selectorType);
    for (usize output = 0; output < outputs.Size(); ++output) {
        const nodegraph::PinDescriptor* pin = FindPin(node, outputs[output]);
        const PlumePinTypeRef type = pin != nullptr ? PlumePinTypeOf(pin->type) : PlumePinTypeRef{};
        if (type.type == PlumeTypes::GenericNumeric) {
            // UE Select는 수치 해석이 없다(ENiagaraNumericOutputTypeSelectionMode::None).
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[output], StringView());
            AddOutput(node, outputs[output], ErrorValue());
            continue;
        }

        // 첫 경우가 기본이고 뒤 경우가 selector == 값일 때 덮는다(UE 번역 — 맞는 경우가 없으면 첫
        // 경우).
        uint32 result = InputValue(node, caseInputs[output], type);
        for (usize index = 1; index < cases; ++index) {
            const uint32 caseInput =
                InputValue(node, caseInputs[index * outputs.Size() + output], type);
            if (boolSelector) {
                result =
                    SelectValues(selectorValue, result, caseInput, type.type, id, outputs[output]);
                continue;
            }

            uint32 condition = ErrorValue();
            if (!values_[selectorValue].IsError()) {
                const Span<const PlumeIrValue> parts = Components(selectorValue);
                const PlumeIrValue operands[] = {ConvertComponent(parts[0], PlumeIrType::Int),
                                                 builder_.ConstantInt(caseValues[index])};
                const PlumeIrValue equal = builder_.Compute(PlumeVmOp::CmpEqI, operands);
                condition = MakeValue(PlumeTypes::Bool, Span<const PlumeIrValue>(&equal, 1));
            }

            result = SelectValues(condition, caseInput, result, type.type, id, outputs[output]);
        }

        AddOutput(node, outputs[output], result);
    }

    return true;
}

bool PlumeScriptTranslator::LowerIf(uint32 node) noexcept {
    // UE If는 static 조건이어도 두 쪽을 컴파일한다(VM select).
    if (!RequireInputs(node)) {
        return false;
    }

    const Guid id = graph_->nodes[node].id;
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs) ||
        caseInputs.Size() != NodeTwoCases * outputs.Size()) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, id, Name(), StringView());
        }

        return FailOutputs(node);
    }

    const uint32 condition =
        InputValue(node, conditionPin_, PlumePinTypeRef{PlumeTypes::Bool, false});
    for (usize output = 0; output < outputs.Size(); ++output) {
        const nodegraph::PinDescriptor* pin = FindPin(node, outputs[output]);
        const PlumePinTypeRef declared =
            pin != nullptr ? PlumePinTypeOf(pin->type) : PlumePinTypeRef{};
        // 일반 수치 출력은 두 입력 타입의 Largest다(UE If ResolveNumerics).
        const PlumeTypeId type =
            CaseOutputType(node, caseInputs.View(), outputs.Size(), output, declared.type);
        if (type == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, id, outputs[output], StringView());
            AddOutput(node, outputs[output], ErrorValue());
            continue;
        }

        const uint32 whenTrue =
            FitValue(InputValue(node, caseInputs[output], declared), type, id, outputs[output]);
        const uint32 whenFalse =
            FitValue(InputValue(node, caseInputs[outputs.Size() + output], declared), type, id,
                     outputs[output]);
        AddOutput(node, outputs[output],
                  SelectValues(condition, whenTrue, whenFalse, type, id, outputs[output]));
    }

    return true;
}

bool PlumeScriptTranslator::LowerStaticSwitch(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = graph_->nodes[node];
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator_, graphNode.properties.bytes.View(),
        GeneratedType<PlumeStaticSwitchNodeProperties>::Schema());
    auto switchType = reader ? reader.Value().ReadInteger(
                                   "switchType", static_cast<int64>(PlumeStaticSwitchType::Bool))
                             : Result<int64>::Failure(reader.Error());
    auto exposeAsPin = reader ? reader.Value().ReadBool("exposeAsPin", false)
                              : Result<bool>::Failure(reader.Error());
    auto parameter = reader ? reader.Value().ReadText("inputParameter")
                            : Result<StringView>::Failure(reader.Error());
    auto enumName =
        reader ? reader.Value().ReadText("enumType") : Result<StringView>::Failure(reader.Error());
    if (!switchType || !exposeAsPin || !parameter || !enumName) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    int32 selector = 0;
    if (exposeAsPin.Value()) {
        const nodegraph::PinDescriptor* pin = FindPin(node, selectorPin_);
        if (pin == nullptr) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, selectorPin_,
                   StringView());
            return FailOutputs(node);
        }

        if (!Require(node, selectorPin_)) {
            return false;
        }

        const uint32 value = InputValue(node, selectorPin_, PlumePinTypeOf(pin->type));
        if (values_[value].IsError()) {
            return FailOutputs(node);
        }

        if (!StaticOf(value, selector)) {
            Report(PlumeCompileMessageCode::StaticNotResolved, graphNode.id, selectorPin_,
                   StringView());
            return FailOutputs(node);
        }
    } else if (!parameter.Value().IsEmpty()) {
        // 노출하지 않은 선택자는 그 이름의 static 값이다(없으면 0 — UE 기본).
        auto name = request_.registry.Names().TryFind(parameter.Value());
        selector = name ? FindStatic(name.Value(), 0) : 0;
    }

    // 경우 수는 핀이 정한다(caseCount·enum 보이는 값 수로 schema가 만든 경우 입력).
    Array<Name> caseInputs(allocator_);
    Array<Name> outputs(allocator_);
    if (!CasePins(node, caseInputs, outputs)) {
        if (!outOfMemory_) {
            Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(),
                   StringView());
        }

        return FailOutputs(node);
    }

    if (outputs.IsEmpty()) {
        return true;
    }

    const int64 cases = static_cast<int64>(caseInputs.Size() / outputs.Size());
    if (cases == 0) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    // UE GetBaseInputChannel: bool은 참이 첫 경우, 정수·enum은 경우 번호를 [0, 경우 수 - 1]로
    // 자른다. Rocks는 enum을 값으로 찾고(PUD56), 범위 밖이면 Warning을 남긴다.
    int64 chosen = selector;
    const auto type = static_cast<PlumeStaticSwitchType>(switchType.Value());
    bool matched = type != PlumeStaticSwitchType::Enum;
    if (type == PlumeStaticSwitchType::Bool) {
        chosen = selector != 0 ? 0 : 1;
    } else if (type == PlumeStaticSwitchType::Enum) {
        auto enumType = PlumeTypeRegistry::Find(enumName.Value());
        int64 visible = 0;
        if (enumType) {
            for (const PlumeEnumValue& value : PlumeTypeRegistry::EnumValues(enumType.Value())) {
                if (value.hidden) {
                    continue;
                }

                if (value.value == selector) {
                    chosen = visible;
                    matched = true;
                    break;
                }

                ++visible;
            }
        }
    }

    if (!matched || chosen < 0 || chosen >= cases) {
        StringBuilder<> text(allocator_);
        static_cast<void>(text.TryAppendFormat("{}", selector));
        Report(PlumeCompileMessageCode::StaticSwitchOutOfRange, graphNode.id, Name(), text.View());
        chosen = chosen < 0 ? 0 : (chosen >= cases ? cases - 1 : chosen);
    }

    return PassCase(node, static_cast<uint32>(chosen), true);
}

bool PlumeScriptTranslator::LowerConvert(uint32 node) noexcept {
    if (!RequireInputs(node)) {
        return false;
    }

    const nodegraph::GraphNode& graphNode = graph_->nodes[node];
    auto reader =
        nodegraph::NodePropertyReader::Open(allocator_, graphNode.properties.bytes.View(),
                                            GeneratedType<PlumeConvertNodeProperties>::Schema());
    auto connections = reader ? reader.Value().OpenStructArray(
                                    "connections", GeneratedType<PlumeConvertConnection>::Schema())
                              : Result<nodegraph::NodePropertyList>::Failure(reader.Error());
    if (!connections) {
        Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, Name(), StringView());
        return FailOutputs(node);
    }

    for (const nodegraph::PinDescriptor& output : Pins(node)) {
        if (output.direction != nodegraph::PinDirection::Output) {
            continue;
        }

        const PlumePinTypeRef outputType = PlumePinTypeOf(output.type);
        Array<PlumeIrType> types(allocator_);
        if (!ComponentTypes(outputType.type, types)) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, graphNode.id, output.key,
                       outputType.type);
            AddOutput(node, output.key, ErrorValue());
            continue;
        }

        // 연결 없는 출력 성분은 0이다.
        Array<PlumeIrValue> components(allocator_);
        for (const PlumeIrType type : types) {
            if (!components.TryPushBack(ConstantOf(type, 0))) {
                outOfMemory_ = true;
                return true;
            }
        }

        NameLease outputLease;
        const StringView outputText = NameText(output.key, outputLease);
        bool failed = false;
        for (usize index = 0; index < connections.Value().Count() && !failed; ++index) {
            auto connection = connections.Value().Element(index);
            auto toPin = connection ? connection.Value().ReadText("toPin")
                                    : Result<StringView>::Failure(connection.Error());
            if (!toPin) {
                outOfMemory_ = outOfMemory_ || toPin.Error() == ErrorCode::OutOfMemory;
                Report(PlumeCompileMessageCode::InvalidNodeProperties, graphNode.id, output.key,
                       StringView());
                failed = true;
                continue;
            }

            if (toPin.Value() != outputText) {
                continue;
            }

            auto fromPin = connection.Value().ReadText("fromPin");
            auto fromComponent = connection.Value().ReadText("fromComponent");
            auto toComponent = connection.Value().ReadText("toComponent");
            auto fromName = fromPin ? request_.registry.Names().TryFind(fromPin.Value())
                                    : Result<Name>::Failure(fromPin.Error());
            const nodegraph::PinDescriptor* input =
                fromName ? FindPin(node, fromName.Value()) : nullptr;
            if (!fromComponent || !toComponent || input == nullptr ||
                input->direction != nodegraph::PinDirection::Input) {
                Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                       fromPin ? fromPin.Value() : StringView());
                failed = true;
                continue;
            }

            const PlumePinTypeRef inputType = PlumePinTypeOf(input->type);
            const uint32 value = InputValue(node, input->key, inputType);
            if (values_[value].IsError()) {
                failed = true;
                continue;
            }

            const Span<const PlumeIrValue> source = Components(value);
            if (fromComponent.Value().IsEmpty() && toComponent.Value().IsEmpty()) {
                // 핀 전체(성분 수가 같아야 한다).
                if (source.Size() != components.Size()) {
                    Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                           fromPin.Value());
                    failed = true;
                    continue;
                }

                for (usize part = 0; part < source.Size(); ++part) {
                    components[part] = ConvertComponent(source[part], types[part]);
                }

                continue;
            }

            uint32 from = 0;
            uint32 to = 0;
            if (!NodeComponentIndex(inputType.type, fromComponent.Value(), from) ||
                !NodeComponentIndex(outputType.type, toComponent.Value(), to) ||
                from >= source.Size() || to >= components.Size()) {
                Report(PlumeCompileMessageCode::InvalidComponent, graphNode.id, output.key,
                       fromComponent.Value());
                failed = true;
                continue;
            }

            components[to] = ConvertComponent(source[from], types[to]);
        }

        AddOutput(node, output.key,
                  failed ? ErrorValue() : MakeValue(outputType.type, components.View()));
    }

    return true;
}

bool PlumeScriptTranslator::LowerAutoConvert(uint32 node) noexcept {
    if (!Require(node, inPin_)) {
        return false;
    }

    const Guid id = graph_->nodes[node].id;
    // 입력 타입은 근원 출력 핀, 출력 타입은 소비 입력 핀 타입이다.
    PlumeTypeId inputType;
    const FrontSource source = ResolveSource(node, inPin_);
    if (source.kind == FrontSource::Kind::Error) {
        // 근원 결함은 이미 메시지를 남겼다.
        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    if (source.kind == FrontSource::Kind::Node) {
        const uint32 value = FindOutput(source.node, source.pin);
        if (value != FrontNone && values_[value].IsError()) {
            AddOutput(node, outPin_, ErrorValue());
            return true;
        }

        inputType = LinkedType(node, inPin_);
    }

    PlumeTypeId outputType;
    Array<nodegraph::GraphEdge> edges(allocator_);
    if (auto collected = view_.CollectEdgesFrom(*graph_, id, outPin_, edges); !collected) {
        outOfMemory_ = outOfMemory_ || collected.Error() == ErrorCode::OutOfMemory;
    } else if (!edges.IsEmpty()) {
        const int32 consumer = NodeIndex(edges[0].toNode);
        const nodegraph::PinDescriptor* pin =
            consumer >= 0 ? FindPin(static_cast<uint32>(consumer), edges[0].toPin) : nullptr;
        if (pin != nullptr) {
            outputType = PlumePinTypeOf(pin->type).type;
        }
    }

    if (outputType == PlumeTypes::GenericNumeric) {
        outputType = inputType;
    }

    if (!inputType.IsValid() || !outputType.IsValid()) {
        Report(PlumeCompileMessageCode::UnresolvedConversion, id, Name(), StringView());
        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    const uint32 value = InputValue(node, inPin_, PlumePinTypeRef{});
    Array<PlumeIrType> types(allocator_);
    if (values_[value].IsError() || !ComponentTypes(outputType, types)) {
        if (!values_[value].IsError()) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, id, outPin_, outputType);
        }

        AddOutput(node, outPin_, ErrorValue());
        return true;
    }

    // 입력 성분을 차례로 옮기고 남는 출력 성분은 0이다.
    const Span<const PlumeIrValue> parts = Components(value);
    Array<PlumeIrValue> components(allocator_);
    for (usize index = 0; index < types.Size(); ++index) {
        const PlumeIrValue part = index < parts.Size()
                                      ? ConvertComponent(parts[index], types[index])
                                      : ConstantOf(types[index], 0);
        if (!components.TryPushBack(part)) {
            outOfMemory_ = true;
            return true;
        }
    }

    AddOutput(node, outPin_, MakeValue(outputType, components.View()));
    return true;
}

bool PlumeScriptTranslator::LowerOp(uint32 node) noexcept {
    const nodegraph::GraphNode& graphNode = graph_->nodes[node];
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

    // PU4b1은 산술 셋만 낮춘다(나머지 연산은 PU4b2 — 6.12.5절).
    if (op->name != NodeAddOp && op->name != NodeSubtractOp && op->name != NodeMulOp) {
        return LowerUnsupported(node, op->name);
    }

    if (!RequireInputs(node)) {
        return false;
    }

    // 입력 타입: genericNumeric 핀은 연결된 값의 타입(연결이 없으면 UnresolvedNumeric — UE).
    Array<uint32> inputs(allocator_);
    Array<PlumeTypeId> types(allocator_);
    bool failed = false;
    for (const nodegraph::PinDescriptor& pin : Pins(node)) {
        if (pin.direction != nodegraph::PinDirection::Input) {
            continue;
        }

        const uint32 value = InputValue(node, pin.key, PlumePinTypeOf(pin.type));
        failed = failed || values_[value].IsError();
        if (!inputs.TryPushBack(value) || !types.TryPushBack(values_[value].type)) {
            outOfMemory_ = true;
            return true;
        }
    }

    PlumeCompileMessageCode warning = PlumeCompileMessageCode::InternalError;
    if (!failed && NodeInputWarning(op->name, types.View(), warning)) {
        Report(warning, graphNode.id, Name(), op->name);
    }

    // 입력이 모두 static이면 컴파일 때 접는다(UE StaticVariableResolveFunction).
    Array<int32> statics(allocator_);
    bool allStatic = !failed && !inputs.IsEmpty();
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

        PlumeTypeId outputType = PlumePinTypeOf(pin.type).type;
        if (failed) {
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        if (outputType == PlumeTypes::GenericNumeric) {
            outputType = op->numericOutputMode == PlumeNumericOutputTypeSelection::Custom
                             ? NodeCustomNumericType(op->name, types.View())
                             : NodeNumericOutputType(types.View(), op->numericOutputMode);
        }

        if (outputType == PlumeTypes::GenericNumeric) {
            Report(PlumeCompileMessageCode::UnresolvedNumeric, graphNode.id, pin.key, op->name);
            AddOutput(node, pin.key, ErrorValue());
            continue;
        }

        if (allStatic && outputType == PlumeTypes::Int) {
            AddOutput(node, pin.key,
                      MakeStatic(outputType, NodeFoldStatic(op->name, statics.View())));
            continue;
        }

        AddOutput(node, pin.key, Arithmetic(*op, inputs.View(), outputType, graphNode.id, pin.key));
    }

    return true;
}

uint32 PlumeScriptTranslator::Arithmetic(const PlumeOp& op, Span<const uint32> inputs,
                                         PlumeTypeId outputType, Guid node, Name pin) noexcept {
    Array<PlumeIrType> types(allocator_);
    if (!ComponentTypes(outputType, types) || types.IsEmpty()) {
        ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, outputType);
        return ErrorValue();
    }

    const PlumeIrType component = types[0];
    for (const PlumeIrType type : types) {
        if (type != component || type == PlumeIrType::Bool) {
            ReportType(PlumeCompileMessageCode::UnsupportedType, node, pin, outputType);
            return ErrorValue();
        }
    }

    const bool integer = component == PlumeIrType::Int;
    PlumeVmOp vmOp = integer ? PlumeVmOp::AddI : PlumeVmOp::Add;
    if (op.name == NodeSubtractOp) {
        vmOp = integer ? PlumeVmOp::SubI : PlumeVmOp::Sub;
    } else if (op.name == NodeMulOp) {
        vmOp = integer ? PlumeVmOp::MulI : PlumeVmOp::Mul;
    }

    // 성분마다 왼쪽부터 접는다. 성분 하나인 입력은 모든 성분에 퍼진다(HLSL 스칼라 확장).
    Array<PlumeIrValue> result(allocator_);
    for (usize input = 0; input < inputs.Size(); ++input) {
        const Span<const PlumeIrValue> parts = Components(inputs[input]);
        if (parts.Size() != 1 && parts.Size() != types.Size()) {
            ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                       values_[inputs[input]].type);
            return ErrorValue();
        }

        for (usize index = 0; index < types.Size(); ++index) {
            const PlumeIrType partType = builder_.TypeOf(parts[parts.Size() == 1 ? 0 : index]);
            if (partType == PlumeIrType::Bool || (integer && partType == PlumeIrType::Float)) {
                ReportType(PlumeCompileMessageCode::IncompatibleOperandTypes, node, pin,
                           values_[inputs[input]].type);
                return ErrorValue();
            }

            const PlumeIrValue part =
                ConvertComponent(parts[parts.Size() == 1 ? 0 : index], component);
            if (input == 0) {
                if (!result.TryPushBack(part)) {
                    outOfMemory_ = true;
                    return ErrorValue();
                }

                continue;
            }

            const PlumeIrValue operands[] = {result[index], part};
            result[index] = builder_.Compute(vmOp, operands);
        }
    }

    return MakeValue(outputType, result.View());
}

} // namespace rocks::plume_compiler_detail
