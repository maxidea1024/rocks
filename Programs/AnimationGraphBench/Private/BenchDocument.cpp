#include "BenchDocument.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraph/AnimationNodeType.h>
#include <Core/Move.h>
#include <NodeGraph/GraphValidation.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <stdio.h>

namespace rocks::animation_graph_bench {

namespace {

constexpr uint64 BenchNodeIdHigh = 0x41474e4f4445ull;
constexpr uint64 BenchGraphIdHigh = 0x41474752ull;
constexpr uint64 BenchClipIdHigh = 0x4147434c4950ull;
constexpr uint32 ClipCount = 32;
constexpr uint32 ParameterCount = 16;
// 섞기 하나와 그 무게를 계산하는 값 노드의 수다. 섞기가 n개인 나무의 잎은 n + 1개다.
constexpr uint32 NodesPerBlend = 5;
// 상태의 노드 여섯과 나가는 전이 둘의 노드 넷씩이다.
constexpr uint32 NodesPerState = 14;
constexpr uint32 MostNameBytes = 32;
// 둘째 전이가 건너뛰는 상태의 수다.
constexpr uint32 TransitionStride = 3;
constexpr StringView ParameterNodeKey = "Animation.Parameter.Float";

// 번호를 붙인 이름이다.
struct NumberedName {
    NumberedName(const char* prefix, uint32 number) noexcept {
        size = snprintf(text, sizeof(text), "%s%u", prefix, number);
    }

    StringView View() const noexcept {
        return StringView(text, static_cast<usize>(size > 0 ? size : 0));
    }

    char text[MostNameBytes];
    int size = 0;
};

} // namespace

BenchDocument::BenchDocument(Allocator& allocator, AnimationDocumentNodeRegistry& nodes) noexcept
    : allocator_(allocator), nodes_(nodes), document_(allocator), parameters_(allocator),
      assets_(allocator) {
}

Name BenchDocument::Intern(StringView text) noexcept {
    auto name = nodes_.Names().TryIntern(text);
    isOk_ = isOk_ && name;
    return name ? name.Value() : Name();
}

nodegraph::Graph* BenchDocument::Find(Guid graph) noexcept {
    // 지금 채우는 그래프는 거의 늘 끝에 있다.
    for (usize index = document_.graphs.Size(); index > 0; --index) {
        if (document_.graphs[index - 1].id == graph) {
            return &document_.graphs[index - 1];
        }
    }

    isOk_ = false;
    return nullptr;
}

bool BenchDocument::Begin() noexcept {
    document_.domain = Intern(AnimationGraphDomainName);
    for (uint32 index = 0; index < ClipCount; ++index) {
        AnimationGraphAssetInfo info;
        info.reference = {AnimationReferenceKind::Clip, Guid{BenchClipIdHigh, index + 1}};
        isOk_ = isOk_ && assets_.TryPushBack(info);
    }

    for (uint32 index = 0; index < ParameterCount; ++index) {
        AnimationGraphParameter parameter;
        parameter.name = Intern(NumberedName("Speed", index).View());
        isOk_ = isOk_ && parameters_.TryPushBack(Move(parameter));
    }

    document_.mainGraph = AddGraph({}, AnimationGraphRole::Main);
    return isOk_;
}

bool BenchDocument::Finish() noexcept {
    return isOk_ &&
           nodegraph::CanonicalizeGraphDocument(document_, nullptr, nodes_.Names(), allocator_);
}

Guid BenchDocument::AddGraph(Guid owner, AnimationGraphRole role) noexcept {
    nodegraph::Graph graph(allocator_);
    graph.id = Guid{BenchGraphIdHigh, nextGraph_++};
    graph.role = role == AnimationGraphRole::Main ? nodegraph::GraphRole::Main
                                                  : nodegraph::GraphRole::DomainDefined;
    graph.domainRole = static_cast<uint32>(role);
    graph.ownerNode = owner;
    const Guid id = graph.id;
    isOk_ = isOk_ && document_.graphs.TryPushBack(Move(graph));
    return id;
}

bool BenchDocument::WriteProperties(nodegraph::GraphNode& node, const AnimationNodeType& type,
                                    StringView name, Guid clip, int32 priority) noexcept {
    if (type.properties == nullptr) {
        return true;
    }

    nodegraph::NodePropertyWriter writer(allocator_, type.properties());
    const bool written = (name.IsEmpty() || writer.WriteText("name", name)) &&
                         (clip == Guid{} || writer.WriteGuid("clip", clip)) &&
                         (priority == 0 || writer.WriteInteger("priority", priority));
    auto record = writer.Finish();
    return written && record && node.properties.bytes.TryAppend(record.Value().View());
}

Guid BenchDocument::AddNode(Guid graph, StringView type, StringView name, Guid clip,
                            int32 priority) noexcept {
    nodegraph::Graph* const target = isOk_ ? Find(graph) : nullptr;
    const AnimationNodeType* const found =
        target != nullptr ? nodes_.Catalog().Find(Intern(type)) : nullptr;
    nodegraph::GraphNode node(allocator_);
    if (found == nullptr || !WriteProperties(node, *found, name, clip, priority)) {
        isOk_ = false;
        return {};
    }

    node.id = Guid{BenchNodeIdHigh, nextNode_++};
    node.type = Intern(type);
    node.typeSchemaVersion = found->version;
    const Guid id = node.id;
    isOk_ = isOk_ && target->nodes.TryPushBack(Move(node));
    return id;
}

Guid BenchDocument::Add(Guid graph, StringView type, StringView name) noexcept {
    return AddNode(graph, type, name, {}, 0);
}

Guid BenchDocument::AddClip(Guid graph) noexcept {
    const Guid clip{BenchClipIdHigh, nextClip_++ % ClipCount + 1};
    return AddNode(graph, AnimationClipNodeKey, {}, clip, 0);
}

Guid BenchDocument::AddParameter(Guid graph) noexcept {
    const NumberedName name("Speed", nextParameter_++ % ParameterCount);
    return Add(graph, ParameterNodeKey, name.View());
}

BenchDocument::Owner BenchDocument::AddOwner(Guid graph, StringView type, StringView name,
                                             AnimationGraphRole role, StringView result) noexcept {
    Owner owner;
    owner.node = Add(graph, type, name);
    owner.graph = AddGraph(owner.node, role);
    owner.result = Add(owner.graph, result);
    return owner;
}

void BenchDocument::Connect(Guid graph, Guid from, StringView fromPin, Guid to,
                            StringView toPin) noexcept {
    nodegraph::Graph* const target = isOk_ ? Find(graph) : nullptr;
    if (target == nullptr) {
        return;
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = Intern(fromPin);
    edge.toNode = to;
    edge.toPin = Intern(toPin);
    isOk_ = isOk_ && target->edges.TryPushBack(edge);
}

bool BenchDocument::BuildBlendTree(uint32 nodeCount) noexcept {
    // 섞기 n개면 모두 (NodesPerBlend + 1)n + 2개다(잎 n + 1개와 출력).
    const uint32 blendCount = nodeCount > 2 ? (nodeCount - 2) / (NodesPerBlend + 1) : 0;
    if (blendCount == 0 || !Begin()) {
        return false;
    }

    const Guid graph = document_.mainGraph;
    Array<Guid> blends(allocator_);
    for (uint32 index = 0; index < blendCount; ++index) {
        const Guid blend = Add(graph, AnimationTwoWayBlendNodeKey);
        const Guid range = Add(graph, "Animation.MapRange");
        const Guid scale = Add(graph, "Animation.Multiply.Float");
        const Guid sum = Add(graph, "Animation.Add.Float");
        Connect(graph, AddParameter(graph), "Value", range, "Value");
        Connect(graph, range, "Result", scale, "A");
        Connect(graph, scale, "Result", sum, "A");
        Connect(graph, sum, "Result", blend, "Weight");
        isOk_ = isOk_ && blends.TryPushBack(blend);
    }

    // blends를 이진 힙의 자리로 본다.
    for (uint32 index = 0; isOk_ && index < blendCount; ++index) {
        const uint32 first = index * 2 + 1;
        const Guid left = first < blendCount ? blends[first] : AddClip(graph);
        const Guid right = first + 1 < blendCount ? blends[first + 1] : AddClip(graph);
        Connect(graph, left, "Pose", blends[index], "A");
        Connect(graph, right, "Pose", blends[index], "B");
    }

    if (isOk_) {
        Connect(graph, blends[0], "Pose", Add(graph, AnimationOutputNodeKey), "Result");
    }

    return Finish();
}

BenchDocument::Owner BenchDocument::AddState(Guid machine, uint32 index) noexcept {
    const Owner state =
        AddOwner(machine, AnimationStateNodeKey, NumberedName("State", index).View(),
                 AnimationGraphRole::State, AnimationOutputNodeKey);
    const Guid blend = Add(state.graph, AnimationTwoWayBlendNodeKey);
    Connect(state.graph, AddClip(state.graph), "Pose", blend, "A");
    Connect(state.graph, AddClip(state.graph), "Pose", blend, "B");
    Connect(state.graph, AddParameter(state.graph), "Value", blend, "Weight");
    Connect(state.graph, blend, "Pose", state.result, "Result");
    return state;
}

void BenchDocument::AddTransition(Guid machine, Guid from, Guid to, int32 priority) noexcept {
    const Guid node = AddNode(machine, AnimationStateTransitionNodeKey, {}, {}, priority);
    const Guid graph = AddGraph(node, AnimationGraphRole::Condition);
    const Guid result = Add(graph, AnimationConditionOutputNodeKey);
    const Guid greater = Add(graph, "Animation.Greater.Float");
    Connect(graph, AddParameter(graph), "Value", greater, "A");
    Connect(graph, greater, "Result", result, "Result");
    Connect(machine, from, "Out", node, "From");
    Connect(machine, node, "To", to, "In");
}

bool BenchDocument::BuildStateMachine(uint32 nodeCount) noexcept {
    // 상태 기계, 입구, 출력이 셋이다.
    const uint32 stateCount = nodeCount > 3 ? (nodeCount - 3) / NodesPerState : 0;
    // 상태가 적으면 두 전이가 같은 상태로 간다.
    if (stateCount <= TransitionStride || !Begin()) {
        return false;
    }

    const Guid main = document_.mainGraph;
    const Owner machine = AddOwner(main, AnimationStateMachineNodeKey, "Locomotion",
                                   AnimationGraphRole::StateMachine, AnimationStateEntryNodeKey);
    Array<Guid> states(allocator_);
    for (uint32 index = 0; index < stateCount; ++index) {
        const Owner state = AddState(machine.graph, index);
        isOk_ = isOk_ && states.TryPushBack(state.node);
    }

    for (uint32 index = 0; isOk_ && index < stateCount; ++index) {
        const Guid from = states[index];
        AddTransition(machine.graph, from, states[(index + 1) % stateCount], 1);
        AddTransition(machine.graph, from, states[(index + TransitionStride) % stateCount], 2);
    }

    if (isOk_) {
        Connect(machine.graph, machine.result, "Out", states[0], "In");
        Connect(main, machine.node, "Pose", Add(main, AnimationOutputNodeKey), "Result");
    }

    return Finish();
}

AnimationGraphCompileInput BenchDocument::Input() const noexcept {
    return {document_,         parameters_.View(), assets_.View(),
            nodes_.Registry(), nodes_.Catalog(),   BenchAsset};
}

uint32 BenchDocument::NodeCount() const noexcept {
    usize count = 0;
    for (const nodegraph::Graph& graph : document_.graphs) {
        count += graph.nodes.Size();
    }

    return static_cast<uint32>(count);
}

uint32 BenchDocument::GraphCount() const noexcept {
    return static_cast<uint32>(document_.graphs.Size());
}

} // namespace rocks::animation_graph_bench
