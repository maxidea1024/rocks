#pragma once

#include <ControlRig/Tests/RigTestNodes.h>

#include <Base/InitializerList.h>
#include <ControlRig/RigRotationOrder.generated.h>
#include <ControlRig/RigRotationOrder.h>
#include <ControlRig/RigValueType.generated.h>
#include <ControlRigTools/ControlRigDiagnosticCode.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <ControlRigTools/ControlRigEventProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRig/RigPinCountProperties.generated.h>
#include <ControlRigTools/ControlRigSwitchProperties.generated.h>
#include <ControlRigTools/ControlRigValueRecord.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>

// ControlRigTools 시험이 함께 쓰는 환경이다(Docs/Design/ControlRig 8.11절): 시험 노드를 등록한
// 등록표와 문서를 만드는 도우미.
namespace rocks::rig_tools_test {

using Code = ControlRigDiagnosticCode;
using nodegraph::ConnectAction;

inline constexpr Guid MainGraphId{0x5249474752415048ull, 1};
inline constexpr uint64 NodeIdHigh = 0x5249474e4f444531ull;
inline constexpr StringView OrderEnumName = "rocks::RigRotationOrder";

// 타입마다 값 하나를 내는 노드의 핀이다. 이름은 타입의 이름이다.
inline constexpr RigNodePin SourcePins[] = {
    RigOutputPin("Bool", RigValueType::Bool),
    RigOutputPin("Int", RigValueType::Int),
    RigOutputPin("Float", RigValueType::Float),
    RigOutputPin("Name", RigValueType::Name),
    RigOutputPin("Vec2", RigValueType::Vec2),
    RigOutputPin("Vec3", RigValueType::Vec3),
    RigOutputPin("Rotator", RigValueType::Rotator),
    RigOutputPin("Quaternion", RigValueType::Quaternion),
    RigOutputPin("Transform", RigValueType::Transform),
    RigOutputPin("Color", RigValueType::Color),
    RigOutputPin("Element", RigValueType::Element),
    RigEnumPin("Enum", RigRotationOrder::XYZ, RigPinDirection::Output),
    RigArrayPin(RigOutputPin("Floats", RigValueType::Float)),
    RigArrayPin(RigOutputPin("Ints", RigValueType::Int)),
};

// 타입마다 값 하나를 받는 노드의 핀이다.
inline constexpr RigNodePin TargetPins[] = {
    RigInputPin("Bool", RigValueType::Bool, true),
    RigInputPin("Int", RigValueType::Int, 7),
    RigInputPin("Float", RigValueType::Float, 1.5),
    RigInputPin("Name", RigValueType::Name, "hand"),
    RigInputPin("Vec2", RigValueType::Vec2, Vec2d(1.0, 2.0)),
    RigInputPin("Vec3", RigValueType::Vec3, Vec3d(1.0, 2.0, 3.0)),
    RigInputPin("Rotator", RigValueType::Rotator, Rotator<double>(10.0, 20.0, 30.0)),
    RigInputPin("Quaternion", RigValueType::Quaternion),
    RigInputPin("Transform", RigValueType::Transform),
    RigInputPin("Color", RigValueType::Color),
    RigInputPin("Element", RigValueType::Element),
    RigEnumPin("Enum", RigRotationOrder::YZX),
    RigArrayPin(RigInputPin("Floats", RigValueType::Float)),
    RigArrayPin(RigInputPin("Ints", RigValueType::Int)),
    RigOutputPin("Result", RigValueType::Float),
};

// 값을 그대로 내고, 계산할 때마다 실패 하나를 남긴다. 몇 번 계산했는지를 실패의 수로 센다.
inline constexpr RigNodePin ProbePins[] = {
    RigInputPin("Value", RigValueType::Float),
    RigOutputPin("Result", RigValueType::Float),
};

inline void EvaluateProbe(RigNodeContext& context, const void*, Span<const RigValueView> inputs,
                          Span<const RigValueSlot> outputs) noexcept {
    context.Fail(RigNodeError::InvalidValue);
    outputs[0].Get<double>() = inputs[0].Get<double>();
}

// 실행할 때 받은 값을 그대로 낸다.
inline constexpr RigNodePin EchoPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Value", RigValueType::Float),
    RigOutputPin("Result", RigValueType::Float),
    RigExecuteOutputPin(),
};

inline void ExecuteEcho(RigExecutionContext&, const void*, Span<const RigValueView> inputs,
                        Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<double>() = inputs[0].Get<double>();
}

// 값을 읽기만 하는 디버그 노드다.
inline constexpr RigNodePin DebugPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Value", RigValueType::Float),
    RigExecuteOutputPin(),
};

inline void ExecuteDebug(RigExecutionContext&, const void*, Span<const RigValueView>,
                         Span<const RigValueSlot>) noexcept {
}

inline RigNodeType DebugNode() noexcept {
    RigNodeType type = rig_test::ExecutionNode("Test.Debug", DebugPins, &ExecuteDebug);
    type.isDebug = true;
    return type;
}

// 받은 두 자리를 고친다. First의 Z에 10을, Second의 Z에 20을 더한다.
inline constexpr RigNodePin PairPins[] = {
    RigExecuteInputPin(),
    RigInOutPin("First", RigValueType::Vec3),
    RigInOutPin("Second", RigValueType::Vec3),
    RigExecuteOutputPin(),
};

inline void ExecutePair(RigExecutionContext&, const void*, Span<const RigValueView>,
                        Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<Vec3d>().z += 10.0;
    outputs[1].Get<Vec3d>().z += 20.0;
}

// 핀은 속성과 상관없지만 count가 13이면 설정을 읽지 못하는 노드다.
struct PickySettings {
    double scale = 1.0;
};

inline Result<void> ReadPickySettings(RigSettingsReader& reader, PickySettings&) noexcept {
    auto count = reader.Properties().ReadInteger("count", 0);
    return count && count.Value() != 13 ? Result<void>::Success()
                                        : Result<void>::Failure(ErrorCode::InvalidArgument);
}

inline RigNodeType PickyNode() noexcept {
    RigNodeType type = rig_test::PureNode("Test.Picky", ProbePins, &EvaluateProbe);
    type.properties = &GeneratedType<RigPinCountProperties>::Schema;
    type.settingsSize = sizeof(PickySettings);
    type.settingsAlign = alignof(PickySettings);
    type.readSettings = &ReadRigSettings<PickySettings, &ReadPickySettings>;
    return type;
}

inline Result<void> MigrateNothing(const nodegraph::NodeMigrationInput&,
                                   nodegraph::NodeMigrationResult&) noexcept {
    return Result<void>::Success();
}

inline void EvaluateNothing(RigNodeContext&, const void*, Span<const RigValueView>,
                            Span<const RigValueSlot>) noexcept {
}

struct ToolsEnv {
    ToolsEnv() noexcept
        : names(allocator), nodes(allocator), documentNodes(allocator, names, nodes) {
        CHECK(names.Initialize());
        rig_test::RegisterTestNodes(nodes);
        CHECK(nodes.Register(rig_test::PureNode("Test.Source", SourcePins, &EvaluateNothing),
                             ModuleLease()));
        CHECK(nodes.Register(rig_test::PureNode("Test.Target", TargetPins, &EvaluateNothing),
                             ModuleLease()));
        CHECK(nodes.Register(rig_test::PureNode("Test.Probe", ProbePins, &EvaluateProbe),
                             ModuleLease()));
        CHECK(nodes.Register(rig_test::ExecutionNode("Test.Pair", PairPins, &ExecutePair),
                             ModuleLease()));
        CHECK(nodes.Register(rig_test::ExecutionNode("Test.Echo", EchoPins, &ExecuteEcho),
                             ModuleLease()));
        CHECK(nodes.Register(PickyNode(), ModuleLease()));
        CHECK(nodes.Register(DebugNode(), ModuleLease()));
        RigNodeType renewed =
            rig_test::ExecutionNode("Test.Renewed", rig_test::CountPins, &rig_test::ExecuteCount);
        renewed.stateSize = sizeof(rig_test::CountState);
        renewed.stateAlign = alignof(rig_test::CountState);
        renewed.version = 2;
        renewed.migrate = &MigrateNothing;
        CHECK(nodes.Register(renewed, ModuleLease()));
        ready = documentNodes.Update().IsOk();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    const ControlRigCatalog& Catalog() const noexcept {
        return documentNodes.Catalog();
    }

    // write가 적은 T의 속성 Record다.
    template <typename T, typename Write>
    Array<uint8> Properties(Write write) noexcept {
        nodegraph::NodePropertyWriter writer(allocator, GeneratedType<T>::Schema());
        write(writer);
        auto bytes = writer.Finish();
        if (!bytes) {
            platform::Fatal("Control rig test properties were not written");
        }

        return Move(bytes.Value());
    }

    Array<uint8> EventName(StringView name) noexcept {
        return Properties<ControlRigEventProperties>(
            [&](auto& writer) noexcept { CHECK(writer.WriteText("name", name)); });
    }

    Array<uint8> PinCount(int64 count) noexcept {
        return Properties<RigPinCountProperties>(
            [&](auto& writer) noexcept { CHECK(writer.WriteInteger("count", count)); });
    }

    Array<uint8> SwitchEnum(StringView name) noexcept {
        return Properties<ControlRigSwitchProperties>(
            [&](auto& writer) noexcept { CHECK(writer.WriteText("enumType", name)); });
    }

    Array<uint8> Variable(StringView name, RigValueType type, bool isArray = false,
                          StringView enumType = StringView()) noexcept {
        return Properties<ControlRigVariableProperties>([&](auto& writer) noexcept {
            CHECK(writer.WriteText("name", name));
            CHECK(writer.WriteEnum("type", type));
            CHECK(writer.WriteBool("isArray", isArray));
            CHECK(writer.WriteText("enumType", enumType));
        });
    }

    SystemAllocator allocator;
    NamePool names;
    RigNodeRegistry nodes;
    ControlRigDocumentNodeRegistry documentNodes;
    bool ready = false;
};

// 주 그래프 하나인 문서다.
struct GraphScene {
    explicit GraphScene(ToolsEnv& environment) noexcept
        : env(environment), document(environment.allocator) {
        document.domain = env.N(ControlRigDomainName);
        document.mainGraph = MainGraphId;
        nodegraph::Graph main(env.allocator);
        main.id = MainGraphId;
        CHECK(document.graphs.TryPushBack(Move(main)));
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    Guid Add(StringView type, const Array<uint8>& properties) noexcept {
        return AddTo(Main(), type, properties);
    }

    Guid AddTo(nodegraph::Graph& graph, StringView type, const Array<uint8>& properties) noexcept {
        nodegraph::GraphNode node(env.allocator);
        node.id = Guid{NodeIdHigh, nextId++};
        node.type = env.N(type);
        const Guid id = node.id;
        const ControlRigCatalogNode* const found = env.Catalog().Find(node.type);
        node.typeSchemaVersion = found != nullptr ? found->Version() : 1;
        CHECK(node.properties.bytes.TryAppend(properties.View()));
        CHECK(graph.nodes.TryPushBack(Move(node)));
        return id;
    }

    // 속성은 모두 기본값이다.
    Guid Add(StringView type) noexcept {
        const ControlRigCatalogNode* const found = env.Catalog().Find(env.N(type));
        if (found == nullptr || found->Properties() == nullptr) {
            return Add(type, Array<uint8>(env.allocator));
        }

        nodegraph::NodePropertyWriter writer(env.allocator, found->Properties()());
        auto bytes = writer.Finish();
        CHECK(bytes);
        return Add(type, bytes.Value());
    }

    nodegraph::GraphNode& Node(Guid id) noexcept {
        return NodeIn(Main(), id);
    }

    static nodegraph::GraphNode& NodeIn(nodegraph::Graph& graph, Guid id) noexcept {
        for (nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return node;
            }
        }

        platform::Fatal("Control rig test node is missing");
    }

    void Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        ConnectIn(Main(), from, fromPin, to, toPin);
    }

    void ConnectIn(nodegraph::Graph& graph, Guid from, StringView fromPin, Guid to,
                   StringView toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = env.N(fromPin);
        edge.toNode = to;
        edge.toPin = env.N(toPin);
        CHECK(graph.edges.TryPushBack(edge));
    }

    void SetPin(Guid node, StringView pin, Span<const double> numbers,
                Span<const StringView> texts = {}) noexcept {
        SetPinIn(Main(), node, pin, numbers, texts);
    }

    void SetPinIn(nodegraph::Graph& graph, Guid node, StringView pin, Span<const double> numbers,
                  Span<const StringView> texts = {}) noexcept {
        auto record = WriteControlRigValueRecord(numbers, texts, env.allocator);
        nodegraph::PinValueEntry entry(env.allocator);
        entry.pin = env.N(pin);
        CHECK(record && entry.value.bytes.TryAppend(record.Value().View()));
        Array<nodegraph::PinValueEntry>& defaults = NodeIn(graph, node).inputDefaults;
        for (nodegraph::PinValueEntry& each : defaults) {
            if (each.pin == entry.pin) {
                each = Move(entry);
                return;
            }
        }

        CHECK(defaults.TryPushBack(Move(entry)));
    }

    void Canonicalize() noexcept {
        CHECK(nodegraph::CanonicalizeGraphDocument(document, nullptr, env.names, env.allocator));
    }

    // 두 핀을 이을 수 있는지 본다.
    nodegraph::ConnectCheck Check(Guid from, StringView fromPin, Guid to,
                                  StringView toPin) noexcept {
        Canonicalize();
        const nodegraph::GraphReadView view(document, env.documentNodes.Registry());
        auto checked = nodegraph::CheckConnection(
            view, MainGraphId, {{from, env.N(fromPin)}, nodegraph::PinDirection::Output},
            {{to, env.N(toPin)}, nodegraph::PinDirection::Input}, env.allocator);
        CHECK(checked);
        return checked ? checked.Value() : nodegraph::ConnectCheck{};
    }

    bool Allows(Guid from, StringView fromPin, Guid to, StringView toPin,
                ConnectAction action = ConnectAction::Make) noexcept {
        const nodegraph::ConnectCheck check = Check(from, fromPin, to, toPin);
        return check.Allowed() && check.verdict.action == action;
    }

    bool Denies(Guid from, StringView fromPin, Guid to, StringView toPin, Code reason) noexcept {
        const nodegraph::ConnectCheck check = Check(from, fromPin, to, toPin);
        return check.block == nodegraph::ConnectBlock::None &&
               check.verdict.action == ConnectAction::Deny &&
               check.verdict.reasonCode == static_cast<uint32>(reason) &&
               !env.Catalog().Schema().ConnectReasonMessage(check.verdict.reasonCode).IsEmpty();
    }

    ToolsEnv& env;
    nodegraph::GraphDocument document;
    uint64 nextId = 1;
};

} // namespace rocks::rig_tools_test
