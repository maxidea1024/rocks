#include <PlumeTools/PlumeGraphBuilder.h>

#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Plume/PlumeCommonAttributes.h>
#include <Plume/PlumeEngineConstants.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeCallNodeProperties.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.generated.h>
#include <PlumeSchema/PlumeEmitterRefNodeProperties.h>
#include <PlumeSchema/PlumeEventNodeProperties.generated.h>
#include <PlumeSchema/PlumeEventNodeProperties.h>
#include <PlumeSchema/PlumeGraphPin.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.h>
#include <PlumeSchema/PlumeOpNodeProperties.generated.h>
#include <PlumeSchema/PlumeOpNodeProperties.h>
#include <PlumeSchema/PlumeOutputNodeProperties.generated.h>
#include <PlumeSchema/PlumeOutputNodeProperties.h>
#include <PlumeSchema/PlumePinListProperties.generated.h>
#include <PlumeSchema/PlumePinListProperties.h>
#include <PlumeSchema/PlumePinValue.generated.h>
#include <PlumeSchema/PlumePinValue.h>

// Plume 그래프 조립
// 구현이다(Docs/Design/Plume/10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절).
namespace rocks {

namespace {

// Plume 노드 속성 schema 판이다(모든 Plume 노드 종류가 1 — PlumeSchemaCatalog 등록과 같다).
constexpr uint32 PlumeGraphNodeSchemaVersion = 1;
// 맵 핀 타입 이름이다.
constexpr StringView BuilderParameterMapType = "parameterMap";

// 값 성분 values를 매개변수 저장소 byte(성분 차례, 각 4 byte)로 out에 담는다.
template <class T>
Result<void> PlumeGraphValueBytes(Span<const T> values, Array<uint8>& out) noexcept {
    const uint8* raw = reinterpret_cast<const uint8*>(values.Data());
    return out.TryAppend(Span<const uint8>(raw, values.Size() * sizeof(T)));
}

} // namespace

PlumeGraphBuilder::PlumeGraphBuilder(Allocator& allocator, nodegraph::GraphDocument& document,
                                     NamePool& names, ObjectRegistry& registry,
                                     const ObjectAccessContext& access, uint64 nodeIdHigh) noexcept
    : allocator_(allocator), document_(document), names_(names), registry_(registry),
      access_(access), nodeIdHigh_(nodeIdHigh) {
}

Result<void> PlumeGraphBuilder::Begin(Guid mainGraph) noexcept {
    if (!document_.graphs.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto domain = Intern(PlumeSchemaDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    nodegraph::Graph graph(allocator_);
    graph.id = mainGraph;
    if (auto added = document_.graphs.TryPushBack(Move(graph)); !added) {
        return added;
    }

    document_.domain = domain.Value();
    document_.mainGraph = mainGraph;
    return Result<void>::Success();
}

nodegraph::Graph& PlumeGraphBuilder::Main() noexcept {
    if (document_.graphs.IsEmpty()) {
        platform::Fatal("PlumeGraphBuilder::Main called before Begin");
    }

    return document_.graphs[0];
}

Result<Name> PlumeGraphBuilder::Intern(StringView text) noexcept {
    return names_.TryIntern(text);
}

Result<void> AppendPlumeGraphPins(NamePool& names, Array<PlumeGraphPin>& out,
                                  Span<const PlumeGraphPinSpec> pins) noexcept {
    for (const PlumeGraphPinSpec& spec : pins) {
        auto name = names.TryIntern(spec.name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto type = names.TryIntern(spec.type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        PlumeGraphPin pin;
        pin.name = name.Value();
        pin.type = type.Value();
        pin.isStatic = spec.isStatic;
        if (auto added = out.TryPushBack(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeGraphBuilder::AppendPins(Array<PlumeGraphPin>& out,
                                           Span<const PlumeGraphPinSpec> pins) noexcept {
    return AppendPlumeGraphPins(names_, out, pins);
}

Result<Array<uint8>> PlumeGraphBuilder::SaveRecord(TypeId type, const void* value) noexcept {
    auto lease = registry_.Types().AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Result<Array<uint8>>::Failure(lease.Error());
    }

    return SaveStructRecord(allocator_, registry_, access_, lease.Value(), value);
}

Result<Guid> PlumeGraphBuilder::AddNode(Name type, uint32 schemaVersion,
                                        Span<const uint8> properties) noexcept {
    if (document_.graphs.IsEmpty()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    const Guid id{nodeIdHigh_, nextId_ + 1};
    nodegraph::GraphNode node(allocator_);
    node.id = id;
    node.type = type;
    node.typeSchemaVersion = schemaVersion;
    if (auto copied = node.properties.bytes.TryAppend(properties); !copied) {
        return Result<Guid>::Failure(copied.Error());
    }

    if (auto added = Main().nodes.TryPushBack(Move(node)); !added) {
        return Result<Guid>::Failure(added.Error());
    }

    ++nextId_;
    return Result<Guid>::Success(id);
}

Result<Guid> PlumeGraphBuilder::Add(PlumeNodeKind kind, Span<const uint8> properties) noexcept {
    auto type = Intern(PlumeNodeTypeName(kind));
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    return AddNode(type.Value(), PlumeGraphNodeSchemaVersion, properties);
}

Result<Guid> PlumeGraphBuilder::AddReroute(const nodegraph::NodeTypeRegistry& types) noexcept {
    return AddNode(types.RerouteType(), nodegraph::RerouteSchemaVersion, Span<const uint8>());
}

Result<Guid> PlumeGraphBuilder::Output(PlumeScriptRole role, Guid stageId) noexcept {
    PlumeOutputNodeProperties properties(allocator_);
    properties.role = role;
    properties.stageId = stageId;
    return AddRecord(PlumeNodeKind::Output, properties);
}

Result<Guid> PlumeGraphBuilder::Input(StringView name, StringView type, PlumeInputUsage usage,
                                      bool isStatic, Span<const uint8> defaultValue) noexcept {
    PlumeInputNodeProperties properties(allocator_);
    auto inputName = Intern(name);
    if (!inputName) {
        return Result<Guid>::Failure(inputName.Error());
    }

    auto inputType = Intern(type);
    if (!inputType) {
        return Result<Guid>::Failure(inputType.Error());
    }

    properties.name = inputName.Value();
    properties.type = inputType.Value();
    properties.isStatic = isStatic;
    properties.usage = usage;
    if (auto copied = properties.defaultValue.TryAppend(defaultValue); !copied) {
        return Result<Guid>::Failure(copied.Error());
    }

    return AddRecord(PlumeNodeKind::Input, properties);
}

Result<Guid> PlumeGraphBuilder::MapGet(Span<const PlumeGraphPinSpec> outputs) noexcept {
    PlumePinListProperties properties(allocator_);
    if (auto pins = AppendPins(properties.outputs, outputs); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(PlumeNodeKind::MapGet, properties);
}

Result<Guid> PlumeGraphBuilder::MapSet(Span<const PlumeGraphPinSpec> inputs) noexcept {
    PlumePinListProperties properties(allocator_);
    if (auto pins = AppendPins(properties.inputs, inputs); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(PlumeNodeKind::MapSet, properties);
}

Result<Guid> PlumeGraphBuilder::Event(PlumeNodeKind kind, StringView eventType,
                                      Span<const PlumeGraphPinSpec> variables) noexcept {
    PlumeEventNodeProperties properties(allocator_);
    auto type = Intern(eventType);
    if (!type) {
        return Result<Guid>::Failure(type.Error());
    }

    properties.eventType = type.Value();
    if (auto pins = AppendPins(properties.variables, variables); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(kind, properties);
}

Result<Guid> PlumeGraphBuilder::Op(StringView name) noexcept {
    return Op(name, Span<const PlumeGraphPinSpec>());
}

Result<Guid> PlumeGraphBuilder::Op(StringView name,
                                   Span<const PlumeGraphPinSpec> pinTypes) noexcept {
    PlumeOpNodeProperties properties(allocator_);
    auto op = Intern(name);
    if (!op) {
        return Result<Guid>::Failure(op.Error());
    }

    properties.op = op.Value();
    if (auto pins = AppendPins(properties.pinTypes, pinTypes); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(PlumeNodeKind::Op, properties);
}

Result<Guid> PlumeGraphBuilder::EmitterRef(Guid emitterId, PlumeScriptRole role) noexcept {
    PlumeEmitterRefNodeProperties properties;
    properties.emitterId = emitterId;
    properties.role = role;
    return AddRecord(PlumeNodeKind::EmitterRef, properties);
}

Result<Guid> PlumeGraphBuilder::Call(StringView name, AssetId script, Guid version,
                                     Span<const PlumeGraphPinSpec> inputs,
                                     Span<const PlumeGraphPinSpec> outputs) noexcept {
    PlumeCallNodeProperties properties(allocator_);
    auto callName = Intern(name);
    if (!callName) {
        return Result<Guid>::Failure(callName.Error());
    }

    properties.name = callName.Value();
    properties.script = script;
    properties.scriptVersion = version;
    if (auto pins = AppendPins(properties.inputs, inputs); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    if (auto pins = AppendPins(properties.outputs, outputs); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(PlumeNodeKind::Call, properties);
}

Result<Guid> PlumeGraphBuilder::CallModule(StringView name, AssetId script, Guid version,
                                           Span<const PlumeGraphPinSpec> inputs) noexcept {
    // Source 다음 inputs다(호출 핀 차례가 그래프 저장 차례 — 편집기 호출 노드와 같다).
    Array<PlumeGraphPinSpec> all(allocator_);
    if (auto reserved = all.TryReserve(inputs.Size() + 1); !reserved) {
        return Result<Guid>::Failure(reserved.Error());
    }

    (void)all.TryPushBack(PlumeGraphPinSpec{"Source", "parameterMap"});
    for (const PlumeGraphPinSpec& input : inputs) {
        (void)all.TryPushBack(input);
    }

    const PlumeGraphPinSpec dest[] = {{"Dest", "parameterMap"}};
    return Call(name, script, version, Span<const PlumeGraphPinSpec>(all.Data(), all.Size()),
                Span<const PlumeGraphPinSpec>(dest));
}

Result<void> PlumeGraphBuilder::AppendModuleInputPins(const nodegraph::GraphDocument& callee,
                                                      Array<PlumeGraphPin>& out) noexcept {
    const nodegraph::Graph* main = nullptr;
    for (const nodegraph::Graph& graph : callee.graphs) {
        if (graph.id == callee.mainGraph) {
            main = &graph;
        }
    }

    if (main == nullptr) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto inputType = Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    auto mapType = Intern(BuilderParameterMapType);
    if (!inputType || !mapType) {
        return Result<void>::Failure(!inputType ? inputType.Error() : mapType.Error());
    }

    auto lease = registry_.Types().AcquireValueType(GeneratedType<PlumeInputNodeProperties>::Id(),
                                                    TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize first = out.Size();
    for (const nodegraph::GraphNode& node : main->nodes) {
        if (!(node.type == inputType.Value())) {
            continue;
        }

        PlumeInputNodeProperties input(allocator_);
        if (!LoadStructRecord(allocator_, registry_, access_, node.properties.bytes.View(),
                              lease.Value(), &input)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (input.usage != PlumeInputUsage::Parameter || !input.exposed ||
            input.type == mapType.Value()) {
            continue;
        }

        auto text = names_.Acquire(input.name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (FindPlumeEngineConstant(text.Value().View()) != nullptr ||
            IsPlumeCommonParticleAttribute(text.Value().View())) {
            continue;
        }

        bool seen = false;
        for (usize index = first; index < out.Size(); ++index) {
            seen = seen || out[index].name == input.name;
        }

        if (seen) {
            continue;
        }

        PlumeGraphPin pin;
        pin.name = input.name;
        pin.type = input.type;
        pin.isStatic = input.isStatic;
        if (auto added = out.TryPushBack(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<Guid> PlumeGraphBuilder::CallModuleFor(StringView name, AssetId script, Guid version,
                                              const nodegraph::GraphDocument& callee) noexcept {
    PlumeCallNodeProperties properties(allocator_);
    auto callName = Intern(name);
    if (!callName) {
        return Result<Guid>::Failure(callName.Error());
    }

    properties.name = callName.Value();
    properties.script = script;
    properties.scriptVersion = version;
    const PlumeGraphPinSpec source[] = {{"Source", BuilderParameterMapType}};
    const PlumeGraphPinSpec dest[] = {{"Dest", BuilderParameterMapType}};
    if (auto pins = AppendPins(properties.inputs, Span<const PlumeGraphPinSpec>(source)); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    if (auto pins = AppendModuleInputPins(callee, properties.inputs); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    if (auto pins = AppendPins(properties.outputs, Span<const PlumeGraphPinSpec>(dest)); !pins) {
        return Result<Guid>::Failure(pins.Error());
    }

    return AddRecord(PlumeNodeKind::Call, properties);
}

Result<void> PlumeGraphBuilder::Connect(Guid from, StringView fromPin, Guid to,
                                        StringView toPin) noexcept {
    auto fromName = Intern(fromPin);
    if (!fromName) {
        return Result<void>::Failure(fromName.Error());
    }

    auto toName = Intern(toPin);
    if (!toName) {
        return Result<void>::Failure(toName.Error());
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromName.Value();
    edge.toNode = to;
    edge.toPin = toName.Value();
    return Main().edges.TryPushBack(edge);
}

nodegraph::GraphNode* PlumeGraphBuilder::Find(Guid id) noexcept {
    if (document_.graphs.IsEmpty()) {
        return nullptr;
    }

    for (nodegraph::GraphNode& node : Main().nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

Result<void> PlumeGraphBuilder::SetRawValue(Guid node, StringView pin,
                                            Span<const uint8> bytes) noexcept {
    nodegraph::GraphNode* target = Find(node);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto pinName = Intern(pin);
    if (!pinName) {
        return Result<void>::Failure(pinName.Error());
    }

    nodegraph::PinValueEntry entry(allocator_);
    entry.pin = pinName.Value();
    if (auto copied = entry.value.bytes.TryAppend(bytes); !copied) {
        return copied;
    }

    return target->inputDefaults.TryPushBack(Move(entry));
}

Result<void> PlumeGraphBuilder::SetValue(Guid node, StringView pin,
                                         Span<const uint8> bytes) noexcept {
    PlumePinValue value(allocator_);
    if (auto copied = value.value.TryAppend(bytes); !copied) {
        return copied;
    }

    auto saved = SaveRecord(GeneratedType<PlumePinValue>::Id(), &value);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    return SetRawValue(node, pin, saved.Value().View());
}

Result<void> PlumeGraphBuilder::SetFloats(Guid node, StringView pin,
                                          Span<const float> values) noexcept {
    Array<uint8> bytes(allocator_);
    if (auto made = PlumeGraphValueBytes(values, bytes); !made) {
        return made;
    }

    return SetValue(node, pin, bytes.View());
}

Result<void> PlumeGraphBuilder::SetInts(Guid node, StringView pin,
                                        Span<const int32> values) noexcept {
    Array<uint8> bytes(allocator_);
    if (auto made = PlumeGraphValueBytes(values, bytes); !made) {
        return made;
    }

    return SetValue(node, pin, bytes.View());
}

Result<void> PlumeGraphBuilder::Disable(Guid node) noexcept {
    nodegraph::GraphNode* target = Find(node);
    if (target == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    target->enableState = nodegraph::NodeEnableState::Disabled;
    return Result<void>::Success();
}

Result<void> PlumeGraphBuilder::Canonicalize() noexcept {
    return nodegraph::CanonicalizeGraphDocument(document_, nullptr, names_, allocator_);
}

} // namespace rocks
