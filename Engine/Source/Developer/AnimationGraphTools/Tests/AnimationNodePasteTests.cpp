#include "AnimationNamedNodeScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Base/InitializerList.h>
#include <NodeGraph/GraphFold.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraphTools/GraphPaste.h>

// 붙인 노드의 이름과 그 이름을 읽는 노드의 시험이다(Docs/Design/AnimationGraph 25.3절).
namespace animation_node_paste_tests {

using namespace animation_graph_tools_test;

constexpr Guid OtherAssetId{0x414e494d47524150ull, 8};
constexpr TextField BrokenField{"name", "Broken"};

struct PasteScene : NamedNodeScene {
    explicit PasteScene(ToolsEnv& environment) noexcept
        : NamedNodeScene(environment), pasted(environment.Memory()) {
    }

    // from에 있는 nodes를 복사해 target에 붙인다. asset은 붙일 문서의 에셋이다.
    bool Paste(Guid from, Span<const Guid> nodes, Guid target, Guid asset = GraphAssetId) noexcept {
        nodegraph::GraphFragment fragment(env.Memory());
        return nodegraph::CopyGraphFragment(document.document, &edit->layout,
                                            env.documentNodes.Registry(), from, nodes, {},
                                            GraphAssetId, fragment) &&
               PasteFragment(fragment, target, asset);
    }

    bool PasteFragment(const nodegraph::GraphFragment& fragment, Guid target,
                       Guid asset = GraphAssetId) noexcept {
        nodegraph::GraphPasteResult result(env.Memory());
        nodegraph::GraphPasteOptions options;
        options.targetAsset = asset;
        options.graph = target;
        if (!nodegraph::BuildPasteCommands(fragment, document.document,
                                           env.documentNodes.Registry(), options, edit->ids,
                                           result) ||
            !edit->Execute(result.commands)) {
            return false;
        }

        pasted.Clear();
        return pasted.TryAppend(result.nodes.View()) &&
               pasted.TryAppend(result.subgraphNodes.View());
    }

    // 마지막에 붙인 것 가운데 old의 새 노드다.
    Guid New(Guid old) const noexcept {
        for (const nodegraph::GraphIdMapping& mapping : pasted) {
            if (mapping.from == old) {
                return mapping.to;
            }
        }

        CHECK(false);
        return Guid{};
    }

    Guid GraphIn(Guid node, AnimationGraphRole role) const noexcept {
        const nodegraph::Graph* graph =
            nodegraph::FindOwnedGraph(document.document, node, static_cast<uint32>(role));
        CHECK(graph != nullptr);
        return graph != nullptr ? graph->id : Guid{};
    }

    Array<nodegraph::GraphIdMapping> pasted;
};

TEST(AnimationNodePaste_StatesGetNewNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid junction = document.AddJunction(machine, "Fork").node;
    const Guid alias = scene.Named(machine, AnimationStateAliasNodeKey, "Any");
    // Idle과 Run을 읽는 값이 전이의 조건에 있다.
    const Guid empty = scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid named = scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "main", "run");
    const Guid seconds =
        scene.Reads(document.go.graph, AnimationStateRemainingSecondsNodeKey, "", "Idle");
    const Guid fraction =
        scene.Reads(document.go.graph, AnimationStateRemainingFractionNodeKey, "Main", "Run");
    const Guid outside = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "Main", "Idle");
    REQUIRE(scene.Open());

    const Guid all[] = {document.idle.node, document.run.node, document.go.node, junction, alias};
    REQUIRE(scene.Paste(machine, all, machine));
    CHECK(scene.TextIs(scene.New(document.idle.node), "name", "Idle_1"));
    CHECK(scene.TextIs(scene.New(document.run.node), "name", "Run_1"));
    CHECK(scene.TextIs(scene.New(junction), "name", "Fork_1"));
    CHECK(scene.TextIs(scene.New(alias), "name", "Any_1"));
    CHECK(scene.TextIs(scene.New(empty), "state", "Idle_1") &&
          scene.TextIs(scene.New(empty), "machine", ""));
    CHECK(scene.TextIs(scene.New(named), "state", "Run_1") &&
          scene.TextIs(scene.New(named), "machine", "main"));
    CHECK(scene.TextIs(scene.New(seconds), "state", "Idle_1") &&
          scene.TextIs(scene.New(fraction), "state", "Run_1"));
    // 원래 것은 그대로다.
    CHECK(scene.TextIs(document.idle.node, "name", "Idle") &&
          scene.TextIs(empty, "state", "Idle") && scene.TextIs(outside, "state", "Idle"));

    // 한 번 더 붙이면 다음 번호다. 함께 붙이지 않은 상태를 읽는 값은 그대로다.
    const Guid some[] = {document.idle.node, document.run.node, document.go.node};
    REQUIRE(scene.Paste(machine, some, machine));
    CHECK(scene.TextIs(scene.New(document.idle.node), "name", "Idle_2"));
    CHECK(scene.TextIs(scene.New(empty), "state", "Idle_2"));
}

// 별칭과 상태는 이름을 함께 쓴다.
TEST(AnimationNodePaste_AliasesShareNamesWithStates) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const MachineDocument::Owner other = document.AddMachine("Other");
    const Guid alias = scene.Named(other.graph, AnimationStateAliasNodeKey, "idle");
    const Guid taken = scene.Named(document.machine.graph, AnimationStateAliasNodeKey, "Jump");
    const MachineDocument::Owner state = document.AddState(other.graph, "Jump");
    REQUIRE(scene.Open());
    const Guid nodes[] = {alias, state.node};
    REQUIRE(scene.Paste(other.graph, nodes, document.machine.graph));
    CHECK(scene.TextIs(scene.New(alias), "name", "idle_1"));
    CHECK(scene.TextIs(scene.New(state.node), "name", "Jump_1"));
    CHECK(scene.TextIs(taken, "name", "Jump"));
}

// 겹치지 않는 이름은 그대로 두고, 새 이름은 함께 붙인 이름까지 피한다. 고친 이름이 다시 바뀌지
// 않는다.
TEST(AnimationNodePaste_NewNamesAvoidThePastedNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const MachineDocument::Owner other = document.AddMachine("Other");
    const MachineDocument::Owner run = document.AddState(other.graph, "RUN");
    const MachineDocument::Owner next = document.AddState(other.graph, "Run_1");
    const MachineDocument::Owner go = document.Go(other.graph, run.node, next.node);
    const Guid reads = scene.Reads(go.graph, AnimationStateWeightNodeKey, "", "Run");
    const Guid readsNext = scene.Reads(go.graph, AnimationStateWeightNodeKey, "", "Run_1");
    // 이름으로 적은 상태 기계는 원래 것이다. 다른 상태 기계에 붙이면 그대로 가리킨다.
    const Guid readsNamed = scene.Reads(go.graph, AnimationStateWeightNodeKey, "Other", "Run");
    REQUIRE(scene.Open());
    const Guid nodes[] = {run.node, next.node, go.node};
    REQUIRE(scene.Paste(other.graph, nodes, document.machine.graph));
    CHECK(scene.TextIs(scene.New(run.node), "name", "RUN_2"));
    CHECK(scene.TextIs(scene.New(next.node), "name", "Run_1"));
    CHECK(scene.TextIs(scene.New(reads), "state", "RUN_2"));
    CHECK(scene.TextIs(scene.New(readsNext), "state", "Run_1"));
    CHECK(scene.TextIs(scene.New(readsNamed), "machine", "Other") &&
          scene.TextIs(scene.New(readsNamed), "state", "Run"));
}

// 다른 문서에 붙이면 이름으로 적은 상태 기계는 원래 문서의 것이다.
TEST(AnimationNodePaste_NamedMachineOfAnotherDocument) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid machine = document.machine.graph;
    const Guid empty = scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid named = scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "Main", "Idle");
    REQUIRE(scene.Open());
    const Guid nodes[] = {document.idle.node, document.run.node, document.go.node};
    REQUIRE(scene.Paste(machine, nodes, machine, OtherAssetId));
    CHECK(scene.TextIs(scene.New(document.idle.node), "name", "Idle_1"));
    CHECK(scene.TextIs(scene.New(empty), "state", "Idle_1"));
    CHECK(scene.TextIs(scene.New(named), "state", "Idle"));
}

// 상태 기계의 이름은 문서 전체에서 겹치지 않는다. 함께 붙은 안쪽 상태는 이름을 지킨다.
TEST(AnimationNodePaste_MachinesAndTheirReaders) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    // Idle 안에 상태 기계 Inner가 있고, 그 안의 상태 이름도 Idle이다.
    const MachineDocument::Owner inner = document.AddMachine("Inner", document.idle.graph);
    const MachineDocument::Owner innerIdle = document.AddState(inner.graph, "Idle");
    const MachineDocument::Owner innerRun = document.AddState(inner.graph, "Run");
    const MachineDocument::Owner innerGo = document.Go(inner.graph, innerIdle.node, innerRun.node);
    const Guid innerEmpty = scene.Reads(innerGo.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid innerNamed =
        scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "Inner", "Idle");
    const Guid readsMain = scene.Reads(MainGraphId, AnimationStateWeightNodeKey, "MAIN", "Idle");
    const TextField secondsFields[] = {{"machine", "Main"}};
    const Guid seconds = document.AddTo(MainGraphId, AnimationStateSecondsNodeKey,
                                        WithText(env, AnimationStateSecondsNodeKey, secondsFields));
    REQUIRE(scene.Open());

    // 바깥 상태 기계를 통째로 붙인다.
    const Guid nodes[] = {document.machine.node, readsMain, seconds};
    REQUIRE(scene.Paste(MainGraphId, nodes, MainGraphId));
    CHECK(scene.TextIs(scene.New(document.machine.node), "name", "Main_1"));
    CHECK(scene.TextIs(scene.New(inner.node), "name", "Inner_1"));
    CHECK(scene.TextIs(scene.New(document.idle.node), "name", "Idle") &&
          scene.TextIs(scene.New(innerIdle.node), "name", "Idle"));
    CHECK(scene.TextIs(scene.New(readsMain), "machine", "Main_1") &&
          scene.TextIs(scene.New(readsMain), "state", "Idle"));
    CHECK(scene.TextIs(scene.New(seconds), "machine", "Main_1"));
    CHECK(scene.TextIs(scene.New(innerNamed), "machine", "Inner_1") &&
          scene.TextIs(scene.New(innerNamed), "state", "Idle"));
    CHECK(scene.TextIs(scene.New(innerEmpty), "machine", "") &&
          scene.TextIs(scene.New(innerEmpty), "state", "Idle"));

    // 바깥 상태만 붙이면 상태의 이름이 바뀌고, 안쪽 상태 기계의 상태를 읽는 값은 바뀌지 않는다.
    const Guid states[] = {document.idle.node, document.run.node, document.go.node};
    REQUIRE(scene.Paste(document.machine.graph, states, document.machine.graph));
    CHECK(scene.TextIs(scene.New(document.idle.node), "name", "Idle_1"));
    CHECK(scene.TextIs(scene.New(inner.node), "name", "Inner_2"));
    CHECK(scene.TextIs(scene.New(innerIdle.node), "name", "Idle"));
    CHECK(scene.TextIs(scene.New(innerEmpty), "state", "Idle"));
    CHECK(scene.TextIs(scene.New(innerNamed), "machine", "Inner_2") &&
          scene.TextIs(scene.New(innerNamed), "state", "Idle"));
}

// 접힌 그래프 안의 값도 둘러싼 상태 기계를 따른다. 상태의 자세 안에 있는 값은 둘러싼 상태 기계가
// 없다.
TEST(AnimationNodePaste_FoldedValuesFollow) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid inCondition =
        scene.Reads(document.go.graph, AnimationStateWeightNodeKey, "", "Idle");
    const Guid inState = scene.Reads(document.idle.graph, AnimationStateWeightNodeKey, "", "Idle");
    REQUIRE(scene.Open());
    nodegraph::GraphCommandList fold(env.Memory());
    const nodegraph::GraphReadView view(document.document, env.documentNodes.Registry());
    REQUIRE(nodegraph::BuildCollapseCommands(view, &scene.edit->layout, document.go.graph,
                                             {&inCondition, 1}, scene.edit->ids, fold));
    REQUIRE(scene.edit->Execute(fold));
    REQUIRE(!(scene.GraphOf(inCondition) == document.go.graph));

    const Guid nodes[] = {document.idle.node, document.run.node, document.go.node};
    REQUIRE(scene.Paste(document.machine.graph, nodes, document.machine.graph));
    CHECK(scene.TextIs(scene.New(inCondition), "state", "Idle_1"));
    CHECK(scene.TextIs(scene.New(inState), "state", "Idle"));
}

TEST(AnimationNodePaste_PosesAndCalls) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid base = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base");
    const Guid use = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "base");
    const Guid call = scene.Named(MainGraphId, AnimationCallGraphNodeKey, "Upper");
    const Guid layer = scene.Named(document.run.graph, AnimationLayerNodeKey, "Lower");
    const Guid input = scene.Named(MainGraphId, AnimationInputPoseNodeKey, "In");
    REQUIRE(scene.Open());
    const Guid both[] = {base, use, call, input};
    REQUIRE(scene.Paste(MainGraphId, both, MainGraphId));
    CHECK(scene.TextIs(scene.New(base), "name", "Base_1"));
    CHECK(scene.TextIs(scene.New(use), "name", "Base_1") && scene.TextIs(use, "name", "base"));
    CHECK(scene.TextIs(scene.New(call), "name", "Upper_1"));
    // 서명의 이름은 사람이 정한다.
    CHECK(scene.TextIs(scene.New(input), "name", "In"));

    // 읽는 노드만 붙이면 원래 자세를 읽는다.
    REQUIRE(scene.Paste(MainGraphId, {&use, 1}, MainGraphId));
    CHECK(scene.TextIs(scene.New(use), "name", "base"));
    // 부르는 노드의 이름은 문서 전체에서 본다.
    REQUIRE(scene.Paste(document.run.graph, {&layer, 1}, document.idle.graph));
    CHECK(scene.TextIs(scene.New(layer), "name", "Lower_1"));
}

// 옛 이름이 같은 노드를 둘 붙이면 어느 것인지 알 수 없어 읽는 쪽을 그대로 둔다. 읽을 수 없는
// 노드와 이름이 없는 노드도 그대로다.
TEST(AnimationNodePaste_KeepsWhatItCannotDecide) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    const Guid first = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "Base");
    const Guid second = scene.Named(MainGraphId, AnimationSavePoseNodeKey, "BASE");
    const Guid use = scene.Named(MainGraphId, AnimationUsePoseNodeKey, "Base");
    const Guid unnamed = scene.Named(document.machine.graph, AnimationStateAliasNodeKey, "");
    // 이름의 바이트가 글이 아니다.
    constexpr StringView Broken = "Broken";
    constexpr uint8 NotText = 0xff;
    Array<uint8> bytes =
        WithText(env, AnimationSavePoseNodeKey, Span<const TextField>(&BrokenField, 1));
    usize start = 0;
    while (start + Broken.ByteCount() <= bytes.Size() &&
           !(StringView(reinterpret_cast<const char*>(bytes.Data() + start), Broken.ByteCount()) ==
             Broken)) {
        ++start;
    }

    REQUIRE(start + Broken.ByteCount() <= bytes.Size());
    bytes[start] = NotText;
    const Guid unreadable = document.AddTo(MainGraphId, AnimationSavePoseNodeKey, bytes);
    REQUIRE(scene.Open());
    const Guid poses[] = {first, second, use};
    REQUIRE(scene.Paste(MainGraphId, poses, MainGraphId));
    CHECK(scene.TextIs(scene.New(use), "name", "Base"));
    CHECK(!scene.TextIs(scene.New(first), "name", "Base") &&
          !scene.TextIs(scene.New(second), "name", "BASE"));
    REQUIRE(scene.Paste(document.machine.graph, {&unnamed, 1}, document.machine.graph));
    CHECK(scene.TextIs(scene.New(unnamed), "name", ""));
    REQUIRE(scene.Paste(MainGraphId, {&unreadable, 1}, MainGraphId));
    const Array<uint8>& kept = document.Node(scene.New(unreadable)).properties.bytes;
    REQUIRE(kept.Size() == bytes.Size());
    CHECK(kept[start] == NotText);
}

// 붙인 수까지 상한을 넘으면 앞 이름을 글자의 경계에서 자른다.
TEST(AnimationNodePaste_LongNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    PasteScene scene(env);
    TwoStateDocument& document = scene.document;
    constexpr StringView Letter = "가";
    String longest(env.Memory());
    REQUIRE(longest.TryAppend("a"));
    while (longest.View().ByteCount() + Letter.ByteCount() <= AnimationMaxNameBytes) {
        REQUIRE(longest.TryAppend(Letter));
    }

    REQUIRE(longest.View().ByteCount() == AnimationMaxNameBytes);
    const Guid machine = document.machine.graph;
    const Guid state = scene.Named(machine, AnimationStateAliasNodeKey, longest.View());
    REQUIRE(scene.Open());
    REQUIRE(scene.Paste(machine, {&state, 1}, machine));
    // "_1"의 두 바이트를 넣으려면 세 바이트짜리 글자 하나가 빠진다.
    String expected(env.Memory());
    REQUIRE(expected.TryAppend(
        longest.View().LeftBytesAtCodePoint(AnimationMaxNameBytes - Letter.ByteCount())));
    REQUIRE(expected.TryAppend("_1"));
    CHECK(scene.TextIs(scene.New(state), "name", expected.View()));

    // 줄인 이름도 있으면 다음 수다.
    REQUIRE(scene.Paste(machine, {&state, 1}, machine));
    expected.Clear();
    REQUIRE(expected.TryAppend(
        longest.View().LeftBytesAtCodePoint(AnimationMaxNameBytes - Letter.ByteCount())));
    REQUIRE(expected.TryAppend("_2"));
    CHECK(scene.TextIs(scene.New(state), "name", expected.View()));
}

} // namespace animation_node_paste_tests
