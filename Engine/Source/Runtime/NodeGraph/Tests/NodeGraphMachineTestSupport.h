#pragma once

#include "NodeGraphMutatorTestSupport.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphSchema.h>

// 하위 그래프를 가진 노드의 시험 도우미다(Docs/Design/NodeGraph 10.2절). 상태 기계 모양의 종류를
// 시험 도메인에 더한다:
//   Test.Machine      출력 Result(Float). 기계 그래프를 함께 만든다.
//   Test.State        입력 In·출력 Out(Flow, 간선 무제한). 상태 그래프를 함께 만든다.
//   Test.Transition   입력 In·출력 Out(Flow, 하나씩). 양 끝이 있어야 한다. 속성 있음. 조건 그래프를
//                     함께 만들고 섞기 그래프는 따로 만든다.
//   Test.Alias        출력 Out(Flow). 속성에 상태의 노드 id를 담는다.
//   Test.StateOutput  입력 Result(Float). 지울 수도 복제할 수도 없다.
//   Test.Nested       하위 그래프의 기본 노드가 또 하위 그래프를 요구한다(Unsupported).
// 기계 그래프에는 상태·전이·별칭만 놓고, 그 셋은 다른 그래프에 놓지 못한다.
namespace rocks::nodegraph_test {

inline constexpr uint32 MachineRole = 1;
inline constexpr uint32 StateRole = 2;
inline constexpr uint32 ConditionRole = 3;
inline constexpr uint32 BlendRole = 4;
inline constexpr uint32 NestedRole = 5;

inline constexpr OwnedGraphRole MachineOwnedGraphs[] = {{MachineRole, "Machine", true}};
inline constexpr OwnedGraphRole StateOwnedGraphs[] = {{StateRole, "State", true}};
inline constexpr OwnedGraphRole TransitionOwnedGraphs[] = {{ConditionRole, "Condition", true},
                                                           {BlendRole, "Blend", false}};
inline constexpr OwnedGraphRole NestedOwnedGraphs[] = {{NestedRole, "Nested", true}};

inline constexpr Guid TestTransitionStruct{0x5445535454524e53ull, 4};
inline constexpr Guid TestAliasStruct{0x54455354414c4941ull, 5};
// 별칭 Record의 필드다.
inline constexpr Guid TestAliasField{0x54455354u, 0x414c4941u};
// WriteNewNodeProperties가 전이에 쓰는 값이다.
inline constexpr uint32 NewTransitionValue = 77;

// 표본에 더하는 기계의 id다.
inline constexpr Guid MachineHost = Id(200);
inline constexpr Guid MachineGraph = Id(201);
inline constexpr Guid MachineStateA = Id(202);
inline constexpr Guid MachineStateB = Id(203);
inline constexpr Guid MachineTransition = Id(204);
inline constexpr Guid MachineAlias = Id(205);
inline constexpr Guid MachineGraphA = Id(206);
inline constexpr Guid MachineGraphB = Id(207);
inline constexpr Guid MachineCondition = Id(208);
inline constexpr Guid MachineOutputA = Id(209);
inline constexpr Guid MachineOutputB = Id(210);
inline constexpr Guid MachineConditionOutput = Id(211);
inline constexpr Guid MachineComment = Id(212);
// 상태 A 그래프 안의 접힌 노드와 그 그래프다.
inline constexpr Guid MachineFoldNode = Id(213);
inline constexpr Guid MachineFold = Id(214);
inline constexpr Guid MachineFoldInput = Id(215);
inline constexpr Guid MachineFoldOutput = Id(216);
inline constexpr Guid MachineFoldAdd = Id(217);

// 별칭 속성 Record를 out에 채운다.
inline Result<void> WriteAliasRecord(Guid state, Array<uint8>& out) noexcept {
    ArchiveWriter writer(out.GetAllocator());
    auto record = RecordWriter::Begin(writer, TestAliasStruct, 1);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (!record.Value().BeginField(TestAliasField) || !writer.WriteGuid(state) ||
        !record.Value().EndField(WireType::Guid) || !record.Value().End()) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> bytes = writer.TakeBytes();
    out.Clear();
    return out.TryAppend(bytes.View());
}

// 별칭 속성이 가리키는 상태다. 읽지 못하면 0이다.
inline Guid ReadAliasRecord(Allocator& allocator, Span<const uint8> bytes) noexcept {
    auto record = RecordReader::Open(allocator, bytes, TestAliasStruct, 1, 1);
    if (!record) {
        return Guid{};
    }

    auto field = record.Value().Find(TestAliasField);
    if (!field) {
        return Guid{};
    }

    auto value = record.Value().OpenValue(field.Value());
    if (!value) {
        return Guid{};
    }

    auto state = value.Value().ReadGuid();
    return state ? state.Value() : Guid{};
}

// 상태 기계 모양 종류의 도메인 규칙이다. TestSchema::extension에 둔다.
class MachineSchema final : public GraphSchema {
public:
    explicit MachineSchema(TestEnv& env) noexcept : env_(env) {
    }

    Name Domain() const noexcept override {
        return env_.domain;
    }

    const PinTypeTable& PinTypes() const noexcept override {
        return env_.schema.table;
    }

    // 상태끼리 이으면 사이에 전이를 넣는다. 전이의 끝이 이미 이어졌으면 바꾼다.
    ConnectVerdict CanConnect(const GraphReadView& view,
                              const ConnectQuery& query) const noexcept override {
        const GraphNode* from =
            query.graph != nullptr ? view.FindNode(*query.graph, query.from.node) : nullptr;
        const GraphNode* to =
            query.graph != nullptr ? view.FindNode(*query.graph, query.to.node) : nullptr;
        if (from != nullptr && to != nullptr && IsStateLike(from->type) && to->type == state) {
            ConnectVerdict verdict;
            verdict.action = ConnectAction::MakeWithConversion;
            verdict.conversionNodeType = transition;
            return verdict;
        }

        return GraphSchema::CanConnect(view, query);
    }

    bool CanPlaceNode(const Graph& context,
                      const NodeTypeDescriptor& type) const noexcept override {
        ++placeQueries;
        if (context.role == GraphRole::Main && type.type == deniedInMain) {
            return false;
        }

        const bool machinePart = IsStateLike(type.type) || type.type == transition;
        const bool machineGraph =
            context.role == GraphRole::DomainDefined && context.domainRole == MachineRole;
        return machinePart == machineGraph;
    }

    Result<void> CreateDefaultNodes(GraphRole role, uint32 domainRole, Guid graph,
                                    GraphIdSource& ids,
                                    GraphCommandList& out) const noexcept override {
        const bool main = role == GraphRole::Main && !(defaultInMain == Name());
        if (!main && (role != GraphRole::DomainDefined || domainRole == MachineRole)) {
            return Result<void>::Success();
        }

        auto id = ids.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        GraphNode node(out.GetAllocator());
        node.id = id.Value();
        node.type = main ? defaultInMain : domainRole == NestedRole ? machine : output;
        node.typeSchemaVersion = 1;
        NodeLayout layout(out.GetAllocator());
        layout.node = node.id;
        return out.AddNode(graph, node, layout);
    }

    Result<void> RemapNodeReferences(const GraphReadView& view, const GraphNode& node,
                                     Span<const GraphIdMapping> ids,
                                     PropertyRecord& properties) const noexcept override {
        static_cast<void>(view);
        if (!(node.type == alias)) {
            return Result<void>::Success();
        }

        const Guid old = ReadAliasRecord(properties.bytes.GetAllocator(), properties.bytes.View());
        for (const GraphIdMapping& mapping : ids) {
            if (mapping.from == old) {
                return WriteAliasRecord(mapping.to, properties.bytes);
            }
        }

        return Result<void>::Success();
    }

    Result<void> WriteNewNodeProperties(const GraphReadView& view, const NodeTypeDescriptor& type,
                                        GraphIdSource* ids, Allocator& allocator,
                                        Array<uint8>& out) const noexcept override {
        if (!(type.type == transition)) {
            return GraphSchema::WriteNewNodeProperties(view, type, ids, allocator, out);
        }

        return FillRecord(out, TestTransitionStruct, 1, NewTransitionValue)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    bool IsStateLike(Name type) const noexcept {
        return type == state || type == alias;
    }

    Name machine;
    Name state;
    Name transition;
    Name alias;
    Name output;
    Name nested;
    // 주 그래프에 놓지 못하게 할 종류다(시험이 정한다).
    Name deniedInMain;
    // 새 주 그래프의 기본 노드 종류다. None이면 만들지 않는다.
    Name defaultInMain;
    // CanPlaceNode가 불린 횟수다.
    mutable uint32 placeQueries = 0;

private:
    TestEnv& env_;
};

// 기계 종류를 등록한다. env보다 뒤에 만들고, 문서보다 앞에 만든다.
struct MachineEnv {
    explicit MachineEnv(TestEnv& testEnv) noexcept : env(testEnv), schema(testEnv) {
        schema.machine = env.Intern("Test.Machine");
        schema.state = env.Intern("Test.State");
        schema.transition = env.Intern("Test.Transition");
        schema.alias = env.Intern("Test.Alias");
        schema.output = env.Intern("Test.StateOutput");
        schema.nested = env.Intern("Test.Nested");
        env.schema.extension = &schema;
        ready = env.ready && RegisterAll();
    }

    ~MachineEnv() {
        env.schema.extension = nullptr;
    }

    MachineEnv(const MachineEnv&) = delete;
    MachineEnv& operator=(const MachineEnv&) = delete;

    bool RegisterAll() noexcept {
        const PinDescriptor resultPins[] = {OutputPin(env.pinResult, TestFloatType, "Result")};
        PinDescriptor stateIn = InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow);
        stateIn.maxEdges = UnlimitedEdges;
        const PinDescriptor statePins[] = {
            stateIn, OutputPin(env.pinOut, TestFlowType, "Out", PinKind::Flow)};
        PinDescriptor transitionOut = OutputPin(env.pinOut, TestFlowType, "Out", PinKind::Flow);
        transitionOut.maxEdges = 1;
        const PinDescriptor transitionPins[] = {
            InputPin(env.pinIn, TestFlowType, "In", PinKind::Flow), transitionOut};
        const PinDescriptor aliasPins[] = {
            OutputPin(env.pinOut, TestFlowType, "Out", PinKind::Flow)};
        const PinDescriptor outputPins[] = {InputPin(env.pinResult, TestFloatType, "Result")};

        NodeTypeDescriptor machine;
        machine.type = schema.machine;
        machine.staticPins = resultPins;
        machine.ownedGraphs = MachineOwnedGraphs;
        machine.menu.displayName = "Machine";

        NodeTypeDescriptor state;
        state.type = schema.state;
        state.staticPins = statePins;
        state.ownedGraphs = StateOwnedGraphs;
        state.menu.displayName = "State";

        NodeTypeDescriptor transition;
        transition.type = schema.transition;
        transition.propertiesStruct = TestTransitionStruct;
        transition.staticPins = transitionPins;
        transition.ownedGraphs = TransitionOwnedGraphs;
        transition.capabilities = DefaultNodeCapabilities | NodeCapabilities::RequiresBothEnds;

        NodeTypeDescriptor alias;
        alias.type = schema.alias;
        alias.propertiesStruct = TestAliasStruct;
        alias.staticPins = aliasPins;

        NodeTypeDescriptor output;
        output.type = schema.output;
        output.staticPins = outputPins;
        output.capabilities = NodeCapabilities::None;

        NodeTypeDescriptor nested;
        nested.type = schema.nested;
        nested.staticPins = resultPins;
        nested.ownedGraphs = NestedOwnedGraphs;
        return env.Register(machine) && env.Register(state) && env.Register(transition) &&
               env.Register(alias) && env.Register(output) && env.Register(nested);
    }

    TestEnv& env;
    MachineSchema schema;
    bool ready = false;
};

inline GraphNode MakeTransition(TestEnv& env, Guid id, uint32 value) noexcept {
    GraphNode node = MakeNode(env, id, env.Intern("Test.Transition"));
    if (!FillRecord(node.properties.bytes, TestTransitionStruct, 1, value)) {
        env.ready = false;
    }

    return node;
}

inline GraphNode MakeAlias(TestEnv& env, Guid id, Guid state) noexcept {
    GraphNode node = MakeNode(env, id, env.Intern("Test.Alias"));
    if (!WriteAliasRecord(state, node.properties.bytes)) {
        env.ready = false;
    }

    return node;
}

// 표본에 기계를 더한다(MutatorEnv의 prepare). 기계 그래프: 상태 A → 전이 → 상태 B, 별칭은 상태 A를
// 가리킨다. 상태 A의 그래프에는 접힌 노드(안에 Add 하나)가 있고 그 결과를 출력에 잇는다. 전이는
// 조건 그래프만 갖는다. 기계 그래프에 주석이 하나 있다.
inline bool AddMachine(TestEnv& env, Sample& sample) noexcept {
    Allocator& allocator = env.allocator;
    const Name stateType = env.Intern("Test.State");
    const Name outputType = env.Intern("Test.StateOutput");
    bool ok = static_cast<bool>(sample.Main().nodes.TryPushBack(
                  MakeNode(env, MachineHost, env.Intern("Test.Machine")))) &&
              static_cast<bool>(sample.layout.graphs[0].nodes.TryPushBack(
                  MakeLayout(env, MachineHost, 50.0f, 60.0f)));
    const auto add = [&](Guid id, uint32 role, Guid owner, StringView title) noexcept -> Graph* {
        auto graph = sample.document.graphs.TryEmplaceBack(allocator);
        auto layout = sample.layout.graphs.TryEmplaceBack(allocator);
        if (!graph || !layout || !layout.Value()->title.TryAssign(title)) {
            ok = false;
            return nullptr;
        }

        graph.Value()->id = id;
        graph.Value()->role = GraphRole::DomainDefined;
        graph.Value()->domainRole = role;
        graph.Value()->ownerNode = owner;
        layout.Value()->graph = id;
        return graph.Value();
    };

    const auto place = [&](Graph* graph, GraphNode node) noexcept {
        const float x = static_cast<float>(node.id.low);
        ok = ok && graph != nullptr;
        if (!ok) {
            return;
        }

        GraphLayout& layout = sample.layout.graphs[sample.layout.graphs.Size() - 1];
        ok = layout.nodes.TryPushBack(MakeLayout(env, node.id, x, 0.0f)) &&
             graph->nodes.TryPushBack(Move(node));
    };

    const auto link = [&](Graph* graph, const GraphEdge& edge) noexcept {
        ok = ok && graph != nullptr && graph->edges.TryPushBack(edge);
    };

    Graph* machine = add(MachineGraph, MachineRole, MachineHost, "Machine");
    place(machine, MakeNode(env, MachineStateA, stateType));
    place(machine, MakeNode(env, MachineStateB, stateType));
    place(machine, MakeTransition(env, MachineTransition, 5));
    place(machine, MakeAlias(env, MachineAlias, MachineStateA));
    // 간선은 받는 노드 순이다(GI5).
    link(machine, MakeEdge(MachineTransition, env.pinOut, MachineStateB, env.pinIn));
    link(machine, MakeEdge(MachineStateA, env.pinOut, MachineTransition, env.pinIn));
    if (ok) {
        CommentBox comment(allocator);
        comment.id = MachineComment;
        GraphLayout& layout = sample.layout.graphs[sample.layout.graphs.Size() - 1];
        ok = static_cast<bool>(layout.comments.TryPushBack(Move(comment)));
    }

    Graph* stateA = add(MachineGraphA, StateRole, MachineStateA, "State");
    place(stateA, MakeNode(env, MachineOutputA, outputType));
    place(stateA, MakeNode(env, MachineFoldNode, env.registry.CollapsedType()));
    link(stateA, MakeEdge(MachineFoldNode, env.pinResult, MachineOutputA, env.pinResult));

    Graph* stateB = add(MachineGraphB, StateRole, MachineStateB, "State");
    place(stateB, MakeNode(env, MachineOutputB, outputType));
    Graph* condition = add(MachineCondition, ConditionRole, MachineTransition, "Condition");
    place(condition, MakeNode(env, MachineConditionOutput, outputType));

    Graph* fold = add(MachineFold, 0, MachineFoldNode, "Fold");
    if (fold != nullptr) {
        fold->role = GraphRole::Collapsed;
        GraphBoundaryPin pin;
        pin.key = env.pinResult;
        pin.type = env.Intern("Float");
        ok = ok && fold->outputs.TryPushBack(pin);
    }

    place(fold, MakeNode(env, MachineFoldInput, env.registry.GraphInputType()));
    place(fold, MakeNode(env, MachineFoldOutput, env.registry.GraphOutputType()));
    place(fold, MakeNode(env, MachineFoldAdd, env.typeAdd));
    link(fold, MakeEdge(MachineFoldAdd, env.pinResult, MachineFoldOutput, env.pinResult));
    return ok && env.ready;
}

// 문서에서 id인 그래프다. 없으면 nullptr이다.
inline const Graph* GraphById(const GraphDocument& document, Guid id) noexcept {
    for (const Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

// 그래프에서 id인 노드다. 없으면 nullptr이다.
inline const GraphNode* NodeById(const Graph& graph, Guid id) noexcept {
    for (const GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return &node;
        }
    }

    return nullptr;
}

// 문서가 배치까지 모든 불변식을 지키는지다.
inline bool IsValidDocument(TestEnv& env, const Sample& sample) noexcept {
    GraphViolationList violations(env.allocator);
    return Validate(env, sample.document, &sample.layout, violations) &&
           violations.items.IsEmpty() && violations.dropped == 0;
}

} // namespace rocks::nodegraph_test
