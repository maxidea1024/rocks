#include "AnimationCallTestScene.h"
#include "AnimationDocumentPrint.h"
#include "AnimationGraphEditTestScene.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <AnimationGraph/Tests/AnimationNodeExtensionProbes.h>
#include <AnimationGraphTools/AnimationGraphAssetEdits.h>
#include <AnimationGraphTools/AnimationGraphSignature.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>

// 에셋을 그래프에 놓는 판정과 명령의 시험이다(Docs/Design/AnimationGraph 27.2절).
namespace animation_graph_asset_edits_tests {

using namespace animation_graph_tools_test;
using nodegraph::GraphCommandList;
using nodegraph::GraphEdge;
using nodegraph::GraphNode;
using Action = AnimationAssetDropAction;
using Block = AnimationAssetDropBlock;
using Kind = AnimationDroppedKind;

constexpr Guid RunId{0x414e494d44524f50ull, 1};
constexpr Guid SprintId{0x414e494d44524f50ull, 2};
constexpr uint32 StateRole = static_cast<uint32>(AnimationGraphRole::State);

AnimationDroppedAsset Dropped(Kind kind, StringView name = "Run", Guid asset = RunId) noexcept {
    AnimationDroppedAsset dropped;
    dropped.kind = kind;
    dropped.asset = {asset};
    dropped.name = name;
    return dropped;
}

struct DropScene {
    explicit DropScene(ToolsEnv& environment) noexcept : env(environment), document(environment) {
    }

    // 문서를 다 만든 뒤에 부른다.
    bool Open() noexcept {
        auto made = SharedPtr<EditScene>::TryMake(env.Memory(), document);
        if (!made) {
            return false;
        }

        edit = made.Value();
        return edit->ready;
    }

    nodegraph::GraphReadView View() const noexcept {
        return nodegraph::GraphReadView(document.document, env.documentNodes.Registry());
    }

    Result<AnimationAssetDropPlan> Plan(const AnimationAssetDropSpot& spot,
                                        Span<const AnimationDroppedAsset> assets) noexcept {
        const nodegraph::GraphReadView view = View();
        return PlanAnimationAssetDrop({view, edit->layout, env.documentNodes, env.Memory()}, spot,
                                      assets);
    }

    template <usize Count>
    Result<AnimationAssetDropPlan> Plan(const AnimationAssetDropSpot& spot,
                                        const AnimationDroppedAsset (&assets)[Count]) noexcept {
        return Plan(spot, Span<const AnimationDroppedAsset>(assets));
    }

    template <usize Count>
    bool Refuses(const AnimationAssetDropSpot& spot, const AnimationDroppedAsset (&assets)[Count],
                 Block block) noexcept {
        const auto plan = Plan(spot, assets);
        return plan && plan.Value().action == Action::None && plan.Value().block == block;
    }

    // 놓고, 되돌리고, 다시 한다. 만든 노드는 dropped에 있다.
    template <usize Count>
    bool Drop(const AnimationAssetDropSpot& spot, const AnimationDroppedAsset (&assets)[Count],
              Action expected) noexcept {
        const nodegraph::GraphReadView view = View();
        const AnimationGraphAssetContext context{view, edit->layout, env.documentNodes,
                                                 env.Memory()};
        const auto plan = PlanAnimationAssetDrop(context, spot, assets);
        if (!plan || plan.Value().action != expected || plan.Value().block != Block::None) {
            return false;
        }

        GraphCommandList list(env.Memory());
        AnimationAssetDropResult result(env.Memory());
        const auto built =
            BuildAnimationAssetDrop(context, plan.Value(), assets, edit->ids, list, result);
        dropped = Move(result.nodes);
        lost = result.lostConnections;
        return built.IsOk() && RunsBothWays(*edit, list);
    }

    bool Is(Guid node, StringView key) noexcept {
        return document.Node(node).type == env.N(key);
    }

    Optional<nodegraph::NodePropertyReader> Read(Guid node) noexcept {
        const GraphNode& found = document.Node(node);
        const AnimationNodeType* const type = env.documentNodes.Catalog().Find(found.type);
        auto reader =
            type != nullptr
                ? OpenAnimationNodeProperties(*type, found.properties.bytes.View(), env.Memory())
                : Result<nodegraph::NodePropertyReader>::Failure(ErrorCode::NotFound);
        return reader ? Optional<nodegraph::NodePropertyReader>(Move(reader.Value()))
                      : Optional<nodegraph::NodePropertyReader>();
    }

    bool Uses(Guid node, StringView field, Guid asset) noexcept {
        auto reader = Read(node);
        const auto value =
            reader ? reader->ReadGuid(field, Guid{}) : Result<Guid>::Failure(ErrorCode::NotFound);
        return value && value.Value() == asset;
    }

    bool Loops(Guid node, bool expected) noexcept {
        auto reader = Read(node);
        const auto value = reader ? reader->ReadBool("loop", !expected)
                                  : Result<bool>::Failure(ErrorCode::NotFound);
        return value && value.Value() == expected;
    }

    bool Named(Guid node, StringView expected) noexcept {
        auto reader = Read(node);
        if (!reader) {
            return false;
        }

        const auto name = reader->ReadText("name");
        return name && name.Value() == expected;
    }

    // node의 pin에 이어진 노드다. 없으면 null이다.
    Guid SourceOf(Guid node, StringView pin) noexcept {
        for (const nodegraph::Graph& graph : document.document.graphs) {
            for (const GraphEdge& edge : graph.edges) {
                if (edge.toNode == node && edge.toPin == env.N(pin)) {
                    return edge.fromNode;
                }
            }
        }

        return Guid{};
    }

    Vec2 PositionOf(Guid node) const noexcept {
        for (const nodegraph::GraphLayout& graph : edit->layout.graphs) {
            for (const nodegraph::NodeLayout& each : graph.nodes) {
                if (each.node == node) {
                    return each.position;
                }
            }
        }

        return Vec2(-1.0f, -1.0f);
    }

    // 상태 안의 결과에 이어진 노드다.
    Guid ShownIn(Guid state) noexcept {
        const nodegraph::Graph* const inside =
            nodegraph::FindOwnedGraph(document.document, state, StateRole);
        if (inside == nullptr) {
            return Guid{};
        }

        for (const GraphNode& node : inside->nodes) {
            if (node.type == env.N(AnimationOutputNodeKey)) {
                return SourceOf(node.id, "Result");
            }
        }

        return Guid{};
    }

    AnimationAssetDropSpot Pin(Guid node, StringView pin,
                               nodegraph::PinDirection direction = nodegraph::PinDirection::Input,
                               Guid graph = MainGraphId) noexcept {
        AnimationAssetDropSpot spot;
        spot.graph = graph;
        spot.pin = nodegraph::GraphMenuPin{{node, env.N(pin)}, direction};
        return spot;
    }

    ToolsEnv& env;
    CallDocument document;
    SharedPtr<EditScene> edit;
    Array<Guid> dropped{env.Memory()};
    uint32 lost = 0;
};

AnimationAssetDropSpot Empty(Guid graph = MainGraphId, Vec2 point = {}) noexcept {
    AnimationAssetDropSpot spot;
    spot.graph = graph;
    spot.point = point;
    return spot;
}

AnimationAssetDropSpot On(Guid node, Guid graph = MainGraphId) noexcept {
    AnimationAssetDropSpot spot;
    spot.graph = graph;
    spot.node = node;
    return spot;
}

// ---- 빈 곳 ----

TEST(AnimationGraphAssetEdits_CreatesPlayers) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    REQUIRE(scene.Open());

    AnimationDroppedAsset clip = Dropped(Kind::Clip);
    clip.loop = false;
    REQUIRE(scene.Drop(Empty(MainGraphId, {32.0f, 64.0f}), {clip}, Action::Create));
    REQUIRE(scene.dropped.Size() == 1);
    CHECK(scene.Is(scene.dropped[0], AnimationClipNodeKey));
    CHECK(scene.Uses(scene.dropped[0], "clip", RunId) && scene.Loops(scene.dropped[0], false));
    CHECK(scene.PositionOf(scene.dropped[0]) == Vec2(32.0f, 64.0f));

    // 로컬 공간 가산 블렌드도 이것이다.
    REQUIRE(scene.Drop(Empty(), {Dropped(Kind::Blend)}, Action::Create));
    REQUIRE(scene.dropped.Size() == 1);
    CHECK(scene.Is(scene.dropped[0], AnimationBlendNodeKey));
    CHECK(scene.Uses(scene.dropped[0], "blend", RunId) && scene.Loops(scene.dropped[0], true));
}

TEST(AnimationGraphAssetEdits_CreatesAimOffset) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    REQUIRE(scene.Open());

    REQUIRE(scene.Drop(Empty(), {Dropped(Kind::MeshAdditiveBlend)}, Action::Create));
    REQUIRE(scene.dropped.Size() == 2);
    const Guid apply = scene.dropped[0];
    const Guid blend = scene.dropped[1];
    CHECK(scene.Is(apply, AnimationApplyAdditiveNodeKey));
    CHECK(scene.Is(blend, AnimationBlendNodeKey) && scene.Uses(blend, "blend", RunId));
    CHECK(scene.SourceOf(apply, "Additive") == blend);
    CHECK(scene.SourceOf(apply, "Base") == Guid{});
    CHECK(scene.PositionOf(blend).x < scene.PositionOf(apply).x);
}

// 부르는 노드의 핀은 서명대로고, 이름은 에셋의 것이다. 겹치면 번호가 붙는다.
TEST(AnimationGraphAssetEdits_CreatesCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    scene.document.Takes("Base");
    scene.document.TakesValue("Speed", AnimationValueType::Float);
    REQUIRE(scene.Open());

    AnimationDroppedAsset first = Dropped(Kind::Graph, "AG_Rifle", CalledGraphId);
    first.signature = &scene.document.signature;
    AnimationDroppedAsset bad = first;
    bad.name = "bad/name";
    REQUIRE(scene.Drop(Empty(), {first, first, bad}, Action::Create));
    REQUIRE(scene.dropped.Size() == 3);
    CHECK(scene.Named(scene.dropped[0], "AG_Rifle"));
    CHECK(scene.Named(scene.dropped[1], "AG_Rifle_1"));
    CHECK(scene.Named(scene.dropped[2], "Graph"));
    for (const Guid call : scene.dropped) {
        CHECK(scene.Is(call, AnimationCallGraphNodeKey));
        CHECK(scene.Uses(call, "graph", CalledGraphId));
        nodegraph::PinList pins(env.Memory());
        const nodegraph::GraphReadView view = scene.View();
        REQUIRE(view.CollectPins(scene.document.Main(), scene.document.Node(call), pins));
        bool hasBase = false;
        for (const nodegraph::PinDescriptor& pin : pins.View()) {
            hasBase = hasBase || pin.key == env.N("Base");
        }

        CHECK(hasBase);
    }

    // 서명을 주지 않으면 만들지 않는다.
    const AnimationDroppedAsset unread = Dropped(Kind::Graph, "AG_Rifle", CalledGraphId);
    const nodegraph::GraphReadView view = scene.View();
    const AnimationGraphAssetContext context{view, scene.edit->layout, env.documentNodes,
                                             env.Memory()};
    const auto plan = scene.Plan(Empty(), {unread});
    REQUIRE(plan);
    GraphCommandList list(env.Memory());
    AnimationAssetDropResult result(env.Memory());
    const auto built = BuildAnimationAssetDrop(context, plan.Value(),
                                               Span<const AnimationDroppedAsset>(&unread, 1),
                                               scene.edit->ids, list, result);
    CHECK(!built && built.Error() == ErrorCode::InvalidArgument && list.Size() == 0);
}

// 끈 차례대로 아래로 늘어놓고, 서로 겹치지 않는다.
TEST(AnimationGraphAssetEdits_StacksMany) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    REQUIRE(scene.Open());

    REQUIRE(scene.Drop(
        Empty(MainGraphId, {16.0f, 0.0f}),
        {Dropped(Kind::Blend), Dropped(Kind::Clip, "Sprint", SprintId), Dropped(Kind::Clip)},
        Action::Create));
    REQUIRE(scene.dropped.Size() == 3);
    CHECK(scene.Is(scene.dropped[0], AnimationBlendNodeKey));
    CHECK(scene.Uses(scene.dropped[1], "clip", SprintId));
    CHECK(scene.Uses(scene.dropped[2], "clip", RunId));
    float last = -1.0f;
    for (const Guid node : scene.dropped) {
        const Vec2 at = scene.PositionOf(node);
        CHECK(at.x == 16.0f && at.y > last);
        last = at.y;
    }
}

TEST(AnimationGraphAssetEdits_RefusesElsewhere) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    const auto machine = scene.document.AddMachine("Main");
    const auto idle = scene.document.AddState(machine.graph, "Idle");
    const auto junction = scene.document.AddJunction(machine.graph, "Fork");
    const auto go = scene.document.Go(machine.graph, idle.node, junction.node);
    const Guid states[] = {idle.node};
    const Guid alias = scene.document.AddAlias(machine.graph, states);
    REQUIRE(scene.Open());

    const AnimationDroppedAsset clip = Dropped(Kind::Clip);
    CHECK(scene.Refuses(Empty(go.graph), {clip}, Block::NotHere));
    for (const Guid node : {junction.node, go.node, alias, machine.result}) {
        CHECK(scene.Refuses(On(node, machine.graph), {clip}, Block::NodeUsesOther));
    }

    CHECK(scene.Refuses(On(machine.node), {clip}, Block::NodeUsesOther));
    // 하나라도 놓을 수 없으면 모두 거절한다.
    CHECK(scene.Refuses(Empty(), {clip, Dropped(Kind::Other)}, Block::NotPlayable));
    CHECK(scene.Refuses(Empty(machine.graph), {Dropped(Kind::Other)}, Block::NotPlayable));

    const auto none = scene.Plan(Empty(), Span<const AnimationDroppedAsset>());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
    const auto lostGraph = scene.Plan(Empty(Guid{1, 1}), {clip});
    CHECK(!lostGraph && lostGraph.Error() == ErrorCode::NotFound);
    const auto lostNode = scene.Plan(On(Guid{1, 1}), {clip});
    CHECK(!lostNode && lostNode.Error() == ErrorCode::NotFound);
}

// ---- 핀 ----

TEST(AnimationGraphAssetEdits_ConnectsPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    scene.document.Takes("Base");
    const Guid pose = scene.document.Add(AnimationReferencePoseNodeKey);
    const Guid blend = scene.document.Add(AnimationTwoWayBlendNodeKey);
    const Guid output = scene.document.Add(AnimationOutputNodeKey);
    scene.document.Connect(pose, "Pose", blend, "A");
    scene.document.Connect(blend, "Pose", output, "Result");
    REQUIRE(scene.Open());

    const AnimationDroppedAsset clip = Dropped(Kind::Clip);
    CHECK(scene.Refuses(scene.Pin(blend, "Weight"), {clip}, Block::NotPoseInput));
    CHECK(scene.Refuses(scene.Pin(blend, "Pose", nodegraph::PinDirection::Output), {clip},
                        Block::NotPoseInput));
    CHECK(scene.Refuses(scene.Pin(blend, "B"), {clip, clip}, Block::OneOnly));

    // 재생 노드는 pose를 받지 않으므로 앞의 선은 끊긴다.
    REQUIRE(scene.Drop(scene.Pin(blend, "A"), {clip}, Action::Connect));
    REQUIRE(scene.dropped.Size() == 1);
    const Guid player = scene.dropped[0];
    CHECK(scene.SourceOf(blend, "A") == player);

    // Apply Additive는 앞의 선을 바탕으로 옮긴다.
    REQUIRE(scene.Drop(scene.Pin(blend, "A"), {Dropped(Kind::MeshAdditiveBlend)}, Action::Connect));
    REQUIRE(scene.dropped.Size() == 2);
    const Guid apply = scene.dropped[0];
    CHECK(scene.SourceOf(blend, "A") == apply);
    CHECK(scene.SourceOf(apply, "Base") == player);
    CHECK(scene.SourceOf(apply, "Additive") == scene.dropped[1]);

    // 가산 입력에는 블렌드만 잇는다.
    REQUIRE(scene.Drop(scene.Pin(apply, "Additive"),
                       {Dropped(Kind::MeshAdditiveBlend, "Aim", SprintId)}, Action::Connect));
    REQUIRE(scene.dropped.Size() == 1);
    CHECK(scene.Is(scene.dropped[0], AnimationBlendNodeKey));
    CHECK(scene.SourceOf(apply, "Additive") == scene.dropped[0]);

    // 부르는 노드도 pose 입력이 있으면 앞의 선을 옮긴다.
    AnimationDroppedAsset graph = Dropped(Kind::Graph, "AG_Rifle", CalledGraphId);
    graph.signature = &scene.document.signature;
    REQUIRE(scene.Drop(scene.Pin(output, "Result"), {graph}, Action::Connect));
    REQUIRE(scene.dropped.Size() == 1);
    CHECK(scene.SourceOf(output, "Result") == scene.dropped[0]);
    CHECK(scene.SourceOf(scene.dropped[0], "Base") == blend);
}

// ---- 노드 ----

TEST(AnimationGraphAssetEdits_ChangesPlayers) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    AnimationClipNodeProperties properties;
    properties.clip = {RunId};
    properties.loop = false;
    const Guid clip = scene.document.Add(AnimationClipNodeKey, env.Save(properties));
    const Guid blend = scene.document.Add(AnimationBlendNodeKey);
    const Guid random = scene.document.Add(AnimationPlayRandomNodeKey);
    REQUIRE(scene.Open());

    CHECK(scene.Refuses(On(clip), {Dropped(Kind::Clip)}, Block::SameAsset));
    CHECK(scene.Refuses(On(clip), {Dropped(Kind::Blend)}, Block::NodeUsesOther));
    CHECK(scene.Refuses(On(blend), {Dropped(Kind::Clip)}, Block::NodeUsesOther));
    CHECK(scene.Refuses(On(random), {Dropped(Kind::Clip)}, Block::NodeUsesOther));
    const AnimationDroppedAsset sprint = Dropped(Kind::Clip, "Sprint", SprintId);
    CHECK(scene.Refuses(On(clip), {sprint, sprint}, Block::OneOnly));

    // 노드의 loop는 그대로다.
    const auto plan = scene.Plan(On(clip), {sprint});
    CHECK(plan && plan.Value().current == AssetId{RunId} && plan.Value().target.node == clip);
    REQUIRE(scene.Drop(On(clip), {sprint}, Action::Change));
    CHECK(scene.Uses(clip, "clip", SprintId) && scene.Loops(clip, false));
    CHECK(scene.dropped.Size() == 1 && scene.dropped[0] == clip);

    // 비어 있던 노드다.
    const auto empty = scene.Plan(On(blend), {Dropped(Kind::MeshAdditiveBlend)});
    CHECK(empty && empty.Value().current == AssetId{});
    REQUIRE(scene.Drop(On(blend), {Dropped(Kind::MeshAdditiveBlend)}, Action::Change));
    CHECK(scene.Uses(blend, "blend", RunId));
}

// 없어진 핀과 그 선은 고아 핀으로 남는다. 앞의 그래프를 다시 고르면 돌아온다.
TEST(AnimationGraphAssetEdits_ChangesCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    scene.document.Takes("Base");
    constexpr StringView Inputs[] = {"Base"};
    constexpr CallPin Pins[] = {{"Speed"}};
    const Guid call = scene.document.Add(AnimationCallGraphNodeKey,
                                         CallOf(env, OtherCalledGraphId, Inputs, Pins, "Upper"));
    const Guid pose = scene.document.Add(AnimationReferencePoseNodeKey);
    scene.document.Connect(pose, "Pose", call, "Base");
    const Guid layer = scene.document.Add(AnimationLayerNodeKey);
    REQUIRE(scene.Open());

    AnimationDroppedAsset graph = Dropped(Kind::Graph, "AG_Rifle", CalledGraphId);
    graph.signature = &scene.document.signature;
    REQUIRE(scene.Drop(On(call), {graph}, Action::Change));
    CHECK(scene.Uses(call, "graph", CalledGraphId) && scene.Named(call, "Upper"));
    CHECK(scene.SourceOf(call, "Base") == pose && scene.lost == 0);

    // 입력이 없는 그래프다.
    const AnimationGraphSignature empty(env.Memory());
    AnimationDroppedAsset plain = Dropped(Kind::Graph, "AG_Plain", OtherCalledGraphId);
    plain.signature = &empty;
    REQUIRE(scene.Drop(On(call), {plain}, Action::Change));
    CHECK(scene.Uses(call, "graph", OtherCalledGraphId) && scene.lost == 0);
    CHECK(scene.SourceOf(call, "Base") == pose);
    REQUIRE(scene.document.Node(call).retainedPins.Size() == 1);
    CHECK(scene.document.Node(call).retainedPins[0].key == env.N("Base"));
    REQUIRE(scene.Drop(On(call), {graph}, Action::Change));
    CHECK(scene.SourceOf(call, "Base") == pose && scene.lost == 0);
    CHECK(scene.document.Node(call).retainedPins.IsEmpty());

    REQUIRE(scene.Drop(On(layer), {graph}, Action::Change));
    CHECK(scene.Uses(layer, "graph", CalledGraphId));
}

// 다른 모듈의 노드다. 에셋 칸의 종류만 본다.
TEST(AnimationGraphAssetEdits_ChangesModuleNodes) {
    using namespace animation_node_probe;
    ToolsEnv env;
    REQUIRE(env.ready);
    constexpr AnimationNodeAssetField CurveField[] = {
        {"curve", &GeneratedType<FloatCurveAsset>::Id,
         [](ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
            Allocator&) noexcept -> Result<SharedPtr<const AnimationNodeAsset>> {
             return Result<SharedPtr<const AnimationNodeAsset>>::Failure(ErrorCode::NotFound);
         }}};
    REQUIRE(env.nodes.Register(FirstOffsetType(CurveField), ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    DropScene scene(env);
    const Guid node = scene.document.Add(FirstOffsetKey);
    REQUIRE(scene.Open());

    AnimationDroppedAsset curve = Dropped(Kind::Other, "Curve");
    curve.type = GeneratedType<AnimationClipNodeProperties>::Id();
    CHECK(scene.Refuses(On(node), {curve}, Block::NodeUsesOther));
    CHECK(scene.Refuses(On(node), {Dropped(Kind::Clip)}, Block::NodeUsesOther));
    curve.type = GeneratedType<FloatCurveAsset>::Id();
    REQUIRE(scene.Drop(On(node), {curve}, Action::Change));
    CHECK(scene.Uses(node, "curve", RunId));
}

// ---- 상태 ----

TEST(AnimationGraphAssetEdits_CreatesStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    const auto machine = scene.document.AddMachine("Main");
    scene.document.AddState(machine.graph, "Run");
    scene.document.AddJunction(machine.graph, "Sprint");
    REQUIRE(scene.Open());

    const AnimationDroppedAsset assets[] = {
        Dropped(Kind::Clip), Dropped(Kind::Blend, "Sprint", SprintId),
        Dropped(Kind::MeshAdditiveBlend, "bad/name"), Dropped(Kind::Clip, "Idle")};
    REQUIRE(scene.Drop(Empty(machine.graph), assets, Action::CreateStates));
    REQUIRE(scene.dropped.Size() == 4);
    CHECK(scene.Named(scene.dropped[0], "Run_1"));
    CHECK(scene.Named(scene.dropped[1], "Sprint_1"));
    CHECK(scene.Named(scene.dropped[2], "State"));
    CHECK(scene.Named(scene.dropped[3], "Idle"));
    float last = -1.0f;
    for (const Guid state : scene.dropped) {
        CHECK(scene.Is(state, AnimationStateNodeKey) && scene.PositionOf(state).y > last);
        last = scene.PositionOf(state).y;
    }

    const Guid clip = scene.ShownIn(scene.dropped[0]);
    REQUIRE(!(clip == Guid{}));
    CHECK(scene.Is(clip, AnimationClipNodeKey) && scene.Uses(clip, "clip", RunId));
    const Guid blend = scene.ShownIn(scene.dropped[1]);
    REQUIRE(!(blend == Guid{}));
    CHECK(scene.Is(blend, AnimationBlendNodeKey) && scene.Uses(blend, "blend", SprintId));
    const Guid apply = scene.ShownIn(scene.dropped[2]);
    REQUIRE(!(apply == Guid{}));
    CHECK(scene.Is(apply, AnimationApplyAdditiveNodeKey));
    CHECK(scene.Is(scene.SourceOf(apply, "Additive"), AnimationBlendNodeKey));
}

TEST(AnimationGraphAssetEdits_FillsStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    const auto machine = scene.document.AddMachine("Main");
    const auto empty = scene.document.AddEmptyState(machine.graph, "Empty");
    const auto posed = scene.document.AddState(machine.graph, "Posed");
    // 결과에 재경유로 이어진 재생 노드다.
    const auto routed = scene.document.AddEmptyState(machine.graph, "Routed");
    const Guid player =
        scene.document.AddTo(routed.graph, AnimationClipNodeKey, env.ClipAsset(RunId));
    const Guid reroute = scene.document.AddTo(routed.graph, nodegraph::RerouteNodeTypeName,
                                              Array<uint8>(env.Memory()));
    scene.document.ConnectIn(routed.graph, player, "Pose", reroute, nodegraph::ReroutePinIn);
    scene.document.ConnectIn(routed.graph, reroute, nodegraph::ReroutePinOut, routed.result,
                             "Result");
    REQUIRE(scene.Open());

    const AnimationDroppedAsset clip = Dropped(Kind::Clip);
    const AnimationDroppedAsset sprint = Dropped(Kind::Clip, "Sprint", SprintId);
    CHECK(scene.Refuses(On(empty.node, machine.graph), {clip, sprint}, Block::OneOnly));
    CHECK(scene.Refuses(On(empty.node, machine.graph), {Dropped(Kind::Other)},
                        Block::StateUsesOther));
    CHECK(scene.Refuses(On(posed.node, machine.graph), {clip}, Block::StateUsesOther));
    CHECK(scene.Refuses(On(routed.node, machine.graph), {Dropped(Kind::Blend)},
                        Block::StateUsesOther));
    CHECK(scene.Refuses(On(routed.node, machine.graph), {clip}, Block::SameAsset));

    REQUIRE(scene.Drop(On(empty.node, machine.graph), {clip}, Action::FillState));
    CHECK(scene.dropped.Size() == 1 && scene.dropped[0] == empty.node);
    const Guid made = scene.ShownIn(empty.node);
    REQUIRE(!(made == Guid{}));
    CHECK(scene.Uses(made, "clip", RunId));

    // 채운 상태에 다시 놓으면 안의 노드의 에셋을 바꾼다.
    REQUIRE(scene.Drop(On(empty.node, machine.graph), {sprint}, Action::Change));
    CHECK(scene.ShownIn(empty.node) == made && scene.Uses(made, "clip", SprintId));
    CHECK(scene.dropped.Size() == 1 && scene.dropped[0] == empty.node);
    REQUIRE(scene.Drop(On(routed.node, machine.graph), {sprint}, Action::Change));
    CHECK(scene.Uses(player, "clip", SprintId));
}

// ---- 노드 메뉴의 Aim Offset ----

// query의 메뉴에서 Aim Offset의 번호다. 없으면 0이다.
uint32 AimOffsetOf(DropScene& scene, const nodegraph::GraphMenuQuery& query) noexcept {
    Array<nodegraph::GraphActionEntry> actions(scene.env.Memory());
    if (!nodegraph::CollectGraphActions(query, scene.env.Memory(), actions)) {
        return 0;
    }

    for (const nodegraph::GraphActionEntry& entry : actions.View()) {
        if (entry.kind == nodegraph::GraphActionKind::Domain && entry.displayName == "Aim Offset") {
            return entry.domainAction;
        }
    }

    return 0;
}

TEST(AnimationGraphAssetEdits_AimOffsetInMenu) {
    ToolsEnv env;
    REQUIRE(env.ready);
    DropScene scene(env);
    const auto machine = scene.document.AddMachine("Main");
    const auto idle = scene.document.AddState(machine.graph, "Idle");
    const auto go = scene.document.Go(machine.graph, idle.node, idle.node);
    const Guid blend = scene.document.Add(AnimationTwoWayBlendNodeKey);
    scene.document.Connect(machine.node, "Pose", blend, "A");
    REQUIRE(scene.Open());

    const nodegraph::GraphReadView view = scene.View();
    nodegraph::GraphMenuQuery query{.view = &view,
                                    .layout = &scene.edit->layout,
                                    .graph = MainGraphId,
                                    .position = {},
                                    .fromPins = {}};
    CHECK(AimOffsetOf(scene, query) != 0);
    query.graph = idle.graph;
    CHECK(AimOffsetOf(scene, query) != 0);
    for (const Guid graph : {machine.graph, go.graph}) {
        query.graph = graph;
        CHECK(AimOffsetOf(scene, query) == 0);
    }

    query.graph = MainGraphId;
    const nodegraph::GraphMenuPin weight[] = {
        {{blend, env.N("Weight")}, nodegraph::PinDirection::Input}};
    query.fromPins = weight;
    CHECK(AimOffsetOf(scene, query) == 0);

    // 핀에서 열면 Apply Additive를 그 핀에 잇는다.
    const nodegraph::GraphMenuPin pose[] = {{{blend, env.N("A")}, nodegraph::PinDirection::Input}};
    query.fromPins = pose;
    const uint32 action = AimOffsetOf(scene, query);
    REQUIRE(action != 0);
    const nodegraph::GraphSchema& schema = env.documentNodes.Catalog().Schema();
    GraphCommandList list(env.Memory());
    REQUIRE(schema.BuildMenuActionCommands(query, action, scene.edit->ids, list));
    REQUIRE(RunsBothWays(*scene.edit, list));
    const Guid apply = scene.SourceOf(blend, "A");
    REQUIRE(!(apply == Guid{}));
    CHECK(scene.Is(apply, AnimationApplyAdditiveNodeKey));
    CHECK(scene.SourceOf(apply, "Base") == machine.node);
    const Guid source = scene.SourceOf(apply, "Additive");
    REQUIRE(!(source == Guid{}));
    CHECK(scene.Is(source, AnimationBlendNodeKey) && scene.Uses(source, "blend", Guid{}));

    const auto unknown = schema.BuildMenuActionCommands(query, action + 1, scene.edit->ids, list);
    CHECK(!unknown && unknown.Error() == ErrorCode::NotFound);
}

} // namespace animation_graph_asset_edits_tests
