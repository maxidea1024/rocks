#include "PlumeNodePins.h"

#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphPassThrough.h>
#include <NodeGraph/GraphReadView.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>
#include <PlumeSchema/PlumeGraphSchema.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumePinType.h>
#include <PlumeSchema/PlumeSchemaCatalog.h>

// 스크립트 그래프 도메인 schema다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.11.2·
// 6.11.5절).
namespace rocks {

namespace {

// 종류 노드의 schema 판(6.11.3절 — 모두 1)이다.
constexpr uint32 PlumeGraphNodeVersion = 1;

// UE NumericStructs다(genericNumeric과 대입 가능한 기반 타입).
constexpr PlumeTypeId PlumeNumericBases[] = {
    PlumeTypes::GenericNumeric, PlumeTypes::Float,    PlumeTypes::Int,
    PlumeTypes::Vec2,           PlumeTypes::Vec3,     PlumeTypes::Vec4,
    PlumeTypes::Color,          PlumeTypes::Position, PlumeTypes::Quat};

// UE ScalarStructs다(float·half·int·bool — enum도 스칼라다).
constexpr PlumeTypeId PlumeScalarBases[] = {PlumeTypes::Float, PlumeTypes::Half, PlumeTypes::Int,
                                            PlumeTypes::Bool};

PlumeTypeClass SchemaClassOf(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr ? layout->typeClass : PlumeTypeClass::GraphOnly;
}

bool SchemaIsEnum(PlumeTypeId type) noexcept {
    return SchemaClassOf(type) == PlumeTypeClass::Enum;
}

bool SchemaIsReference(PlumeTypeId type) noexcept {
    const PlumeTypeClass typeClass = SchemaClassOf(type);
    return typeClass == PlumeTypeClass::Object || typeClass == PlumeTypeClass::DataPort;
}

// UE GetStruct다: enum의 기반은 int다.
PlumeTypeId SchemaBaseStruct(PlumeTypeId type) noexcept {
    return SchemaIsEnum(type) ? PlumeTypes::Int : type;
}

bool SchemaContains(Span<const PlumeTypeId> set, PlumeTypeId type) noexcept {
    for (const PlumeTypeId entry : set) {
        if (entry == type) {
            return true;
        }
    }

    return false;
}

// UE operator==(정적 표지 포함)로 ref가 비정적 type인지다.
bool SchemaIsPlain(PlumePinTypeRef ref, PlumeTypeId type) noexcept {
    return ref.type == type && !ref.isStatic;
}

bool SchemaIsScalar(PlumePinTypeRef ref) noexcept {
    return SchemaContains(Span<const PlumeTypeId>(PlumeScalarBases), ref.type) ||
           SchemaIsEnum(ref.type);
}

bool SchemaIsNumeric(PlumePinTypeRef ref) noexcept {
    return SchemaContains(Span<const PlumeTypeId>(PlumeNumericBases), SchemaBaseStruct(ref.type));
}

// graph의 노드 node가 type 종류인지다.
bool SchemaNodeIs(const nodegraph::Graph& graph, Guid node, Name type) noexcept {
    for (const nodegraph::GraphNode& entry : graph.nodes) {
        if (entry.id == node) {
            return !type.IsNone() && entry.type == type;
        }
    }

    return false;
}

// UE 엔진 매개변수 이름공간이다(FNiagaraParameterUtilities::IsEngineParameter).
constexpr StringView SchemaEngineNamespace = "Engine";
constexpr StringView SchemaNameSeparator = ".";

// MapGet 기본값 입력 핀 key("<이름> Default")의 이름이 엔진 매개변수인지다(첫 마디 Engine, 대소문자
// 무시). 이름을 읽지 못하면 참(연결을 막는 쪽)이다.
bool SchemaIsEngineDefaultPin(const nodegraph::GraphReadView& view, Name key) noexcept {
    auto lease = view.Registry().Names().Acquire(key);
    if (!lease) {
        return true;
    }

    StringView first;
    StringView rest;
    return lease.Value().View().Split(SchemaNameSeparator, first, rest,
                                      StringComparison::CaseSensitive) &&
           EqualsIgnoringAsciiCase(first, SchemaEngineNamespace);
}

nodegraph::ConnectVerdict SchemaDeny(PlumeConnectReason reason) noexcept {
    nodegraph::ConnectVerdict verdict;
    verdict.reasonCode = static_cast<uint32>(reason);
    return verdict;
}

} // namespace

PlumeGraphSchema::PlumeGraphSchema(const PlumeSchemaCatalog& catalog, Allocator& scratch) noexcept
    : catalog_(catalog), scratch_(scratch) {
}

Name PlumeGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& PlumeGraphSchema::PinTypes() const noexcept {
    return catalog_.PinTypes();
}

bool PlumeGraphSchema::Assignable(PlumePinTypeRef input, PlumePinTypeRef output) noexcept {
    // 객체·데이터 포트는 같은 타입끼리만이다(UE GetClass 비교).
    if (SchemaIsReference(input.type) || SchemaIsReference(output.type)) {
        return input.type == output.type && input.isStatic == output.isStatic;
    }

    // enum 입력은 같은 enum에서만, enum 출력은 같은 enum 또는 비정적 int로만 간다.
    if (SchemaIsEnum(input.type) && input.type != output.type) {
        return false;
    }

    if (SchemaIsEnum(output.type) && input.type != output.type &&
        !SchemaIsPlain(input, PlumeTypes::Int)) {
        return false;
    }

    // 정적은 정적·비정적으로 가고, 비정적은 정적으로 가지 못한다(같은 기반 타입일 때).
    if (input.type == output.type) {
        if (output.isStatic) {
            return true;
        }

        if (input.isStatic) {
            return false;
        }
    }

    if (SchemaBaseStruct(input.type) == SchemaBaseStruct(output.type)) {
        return true;
    }

    if (SchemaIsScalar(input) && SchemaIsScalar(output)) {
        return (SchemaIsPlain(input, PlumeTypes::Int) &&
                SchemaIsPlain(output, PlumeTypes::Float)) ||
               (SchemaIsPlain(output, PlumeTypes::Int) &&
                SchemaIsPlain(input, PlumeTypes::Float)) ||
               (SchemaIsPlain(input, PlumeTypes::Int) && SchemaIsPlain(output, PlumeTypes::Bool)) ||
               (SchemaIsPlain(output, PlumeTypes::Int) && SchemaIsPlain(input, PlumeTypes::Bool));
    }

    // 엄격 모드라 position ↔ vec3는 여기서 대입할 수 없다(PUD51).
    if ((SchemaIsPlain(input, PlumeTypes::Color) && SchemaIsPlain(output, PlumeTypes::Vec4)) ||
        (SchemaIsPlain(output, PlumeTypes::Color) && SchemaIsPlain(input, PlumeTypes::Vec4))) {
        return true;
    }

    return (SchemaIsPlain(input, PlumeTypes::GenericNumeric) && SchemaIsNumeric(output)) ||
           (SchemaIsPlain(output, PlumeTypes::GenericNumeric) && SchemaIsNumeric(input));
}

bool PlumeGraphSchema::NumericInput(PlumePinTypeRef type) noexcept {
    return !type.isStatic && type.type != PlumeTypes::GenericNumeric && SchemaIsNumeric(type);
}

bool PlumeGraphSchema::Lossy(PlumePinTypeRef from, PlumePinTypeRef to) noexcept {
    const auto pair = [&from, &to](PlumeTypeId a, PlumeTypeId b) noexcept {
        return (from.type == a && to.type == b) || (from.type == b && to.type == a);
    };

    return pair(PlumeTypes::Int, PlumeTypes::Float) || pair(PlumeTypes::Bool, PlumeTypes::Float) ||
           pair(PlumeTypes::Position, PlumeTypes::Vec3);
}

nodegraph::ConnectVerdict
PlumeGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                             const nodegraph::ConnectQuery& query) const noexcept {
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr ||
        query.from.node == query.to.node || query.fromPin->kind != query.toPin->kind) {
        return SchemaDeny(PlumeConnectReason::None);
    }

    // MapGet 기본값 입력(값 편집은 ReadOnly)은 연결을 받는다(Custom 기본값 모드 — 06.12.17
    // PUD107, 모드에 맞지 않는 연결은 컴파일러가 막는다). 엔진 매개변수 기본값 핀만 막는다(UE
    // SynchronizeDefaultInputPin — 숨김·연결 불가·값 무시).
    if (query.toPin->valuePolicy == nodegraph::PinValuePolicy::ReadOnly &&
        SchemaNodeIs(*query.graph, query.to.node, catalog_.TypeName(PlumeNodeKind::MapGet)) &&
        SchemaIsEngineDefaultPin(view, query.toPin->key)) {
        return SchemaDeny(PlumeConnectReason::NotConnectable);
    }

    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle) {
        // 순환 검사 자체가 실패했다(할당 등) — 순환과 구분해 알린다.
        return SchemaDeny(PlumeConnectReason::CycleCheckFailed);
    }

    if (cycle.Value()) {
        return SchemaDeny(PlumeConnectReason::Cycle);
    }

    const nodegraph::PinTypeId fromType = query.fromPin->type;
    const nodegraph::PinTypeId toType = query.toPin->type;
    if (fromType == nodegraph::UnresolvedPinType || toType == nodegraph::UnresolvedPinType) {
        return GraphSchema::CanConnect(view, query);
    }

    const PlumePinTypeRef output = PlumePinTypeOf(fromType);
    const PlumePinTypeRef input = PlumePinTypeOf(toType);
    if (!PlumeIsKnownPinType(output) || !PlumeIsKnownPinType(input)) {
        return SchemaDeny(PlumeConnectReason::UnknownType);
    }

    const bool outputMap = output.type == PlumeTypes::ParameterMap;
    const bool inputMap = input.type == PlumeTypes::ParameterMap;
    if (outputMap != inputMap) {
        return SchemaDeny(PlumeConnectReason::TypeMismatch);
    }

    nodegraph::ConnectVerdict verdict;
    if (outputMap || Assignable(input, output)) {
        verdict.action = query.toEdgeCount >= query.toPin->maxEdges
                             ? nodegraph::ConnectAction::MakeReplacingInput
                             : nodegraph::ConnectAction::Make;
        if (Lossy(output, input)) {
            verdict.reasonCode = static_cast<uint32>(PlumeConnectReason::LossyConversion);
        }

        return verdict;
    }

    // 대입할 수 없다: 입력이 객체·포트이거나 정적이 끼면 변환할 수 없고, 아니면 자동 변환 노드를
    // 끼운다(UE CanCreateConnection — 출력 쪽 객체는 막지 않는다,
    // CONNECT_RESPONSE_MAKE_WITH_CONVERSION_NODE).
    if (SchemaIsReference(input.type) || input.isStatic || output.isStatic) {
        return SchemaDeny(PlumeConnectReason::TypeMismatch);
    }

    const Name conversion = catalog_.TypeName(PlumeNodeKind::AutoConvert);
    if (conversion.IsNone()) {
        return SchemaDeny(PlumeConnectReason::TypeMismatch);
    }

    verdict.action = nodegraph::ConnectAction::MakeWithConversion;
    verdict.conversionNodeType = conversion;
    verdict.reasonCode = static_cast<uint32>(PlumeConnectReason::ConversionInserted);
    return verdict;
}

Result<void> PlumeGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 /*domainRole*/,
                                                  Guid graph, nodegraph::GraphIdSource& ids,
                                                  nodegraph::GraphCommandList& out) const noexcept {
    if (role != nodegraph::GraphRole::Main) {
        return Result<void>::Success();
    }

    const Name outputType = catalog_.TypeName(PlumeNodeKind::Output);
    if (outputType.IsNone()) {
        // 종류 표가 등록되지 않았다.
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    // 빈 속성 = 모듈 역할(입력 Source 하나)이다. 문서 종류에 맞는 역할은 만드는 쪽이 바꾼다.
    nodegraph::GraphNode node(scratch_);
    node.id = id.Value();
    node.type = outputType;
    node.typeSchemaVersion = PlumeGraphNodeVersion;
    nodegraph::NodeLayout layout(scratch_);
    layout.node = node.id;
    layout.position = Vec2(0.0f, 0.0f);
    return out.AddNode(graph, node, layout);
}

Result<void> PlumeGraphSchema::PinTypeStoredName(nodegraph::PinTypeId type,
                                                 String& out) const noexcept {
    out.Clear();
    const PlumePinTypeRef ref = PlumePinTypeOf(type);
    if (!PlumeIsKnownPinType(ref)) {
        return Result<void>::Success();
    }

    // 사용자 타입 번호는 등록 순서라 저장하지 않는다(5.8.1절) — 타입 등록표 이름을 쓴다.
    if (ref.isStatic) {
        if (auto prefix = out.TryAppend(PlumeStaticPinTypePrefix); !prefix) {
            return prefix;
        }
    }

    return out.TryAppend(PlumeTypeRegistry::Name(ref.type));
}

nodegraph::PinTypeId PlumeGraphSchema::FindPinTypeByStoredName(StringView name) const noexcept {
    const bool isStatic = name.StartsWith(PlumeStaticPinTypePrefix);
    const StringView base =
        isStatic ? name.SliceBytes(PlumeStaticPinTypePrefix.ByteCount(),
                                   name.ByteCount() - PlumeStaticPinTypePrefix.ByteCount())
                 : name;
    if (base.IsEmpty()) {
        return nodegraph::UnresolvedPinType;
    }

    auto type = PlumeTypeRegistry::Find(base);
    if (!type || !PlumeIsKnownPinType(PlumePinTypeRef{type.Value(), isStatic})) {
        return nodegraph::UnresolvedPinType;
    }

    return PlumePinType(type.Value(), isStatic);
}

Result<bool> PlumeGraphSchema::FindPassThroughPins(const nodegraph::GraphReadView& view,
                                                   const nodegraph::Graph& graph,
                                                   const nodegraph::GraphNode& node,
                                                   Allocator& scratch,
                                                   nodegraph::PassThroughPair& out) const noexcept {
    PlumeNodeKind kind = PlumeNodeKind::Input;
    if (!catalog_.FindKind(node.type, kind)) {
        return nodegraph::DefaultPassThroughPins(view, graph, node, scratch, out);
    }

    StringView inputText;
    StringView outputText;
    switch (kind) {
    case PlumeNodeKind::MapSet:
    case PlumeNodeKind::MapFor:
    case PlumeNodeKind::Assignment:
    case PlumeNodeKind::OutputTag:
    case PlumeNodeKind::ReadEvent:
    case PlumeNodeKind::WriteEvent:
        inputText = plume_schema_pins::SourcePinName;
        outputText = plume_schema_pins::DestPinName;
        break;
    case PlumeNodeKind::EmitterRef:
        inputText = plume_schema_pins::InputMapPinName;
        outputText = plume_schema_pins::OutputMapPinName;
        break;
    case PlumeNodeKind::Call: {
        // 모듈 Call의 맵 핀은 속성 목록 안 이름이다. 첫 맵 입력·출력을 쓴다.
        nodegraph::PinList pins(scratch);
        if (auto collected = view.CollectPins(graph, node, pins); !collected) {
            return Result<bool>::Failure(collected.Error());
        }

        const nodegraph::PinTypeId mapType = PlumePinType(PlumeTypes::ParameterMap, false);
        Name input;
        Name output;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            if (pin.type != mapType) {
                continue;
            }

            if (pin.direction == nodegraph::PinDirection::Input && input.IsNone()) {
                input = pin.key;
            } else if (pin.direction == nodegraph::PinDirection::Output && output.IsNone()) {
                output = pin.key;
            }
        }

        if (input.IsNone() || output.IsNone()) {
            return Result<bool>::Success(false);
        }

        out = nodegraph::PassThroughPair{input, output};
        return Result<bool>::Success(true);
    }
    default:
        return nodegraph::DefaultPassThroughPins(view, graph, node, scratch, out);
    }

    // 고정 핀 이름은 catalog 등록 때 intern했으므로 찾기만 한다.
    NamePool& names = view.Registry().Names();
    auto input = names.TryFind(inputText);
    auto output = names.TryFind(outputText);
    if (!input || !output) {
        return Result<bool>::Success(false);
    }

    out = nodegraph::PassThroughPair{input.Value(), output.Value()};
    return Result<bool>::Success(true);
}

StringView PlumeGraphSchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<PlumeConnectReason>(reasonCode)) {
    case PlumeConnectReason::TypeMismatch:
        return "The pin types are not compatible.";
    case PlumeConnectReason::Cycle:
        return "The connection would create a cycle.";
    case PlumeConnectReason::UnknownType:
        return "A pin type is not registered.";
    case PlumeConnectReason::LossyConversion:
        return "Converting this type may lose precision.";
    case PlumeConnectReason::ConversionInserted:
        return "A Convert node will be inserted between the pins.";
    case PlumeConnectReason::NotConnectable:
        return "This pin does not accept connections.";
    case PlumeConnectReason::CycleCheckFailed:
        return "The cycle check could not run.";
    case PlumeConnectReason::None:
        break;
    }

    return StringView();
}

} // namespace rocks
