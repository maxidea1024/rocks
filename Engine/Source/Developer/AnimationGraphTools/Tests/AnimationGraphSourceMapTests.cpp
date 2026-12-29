#include "AnimationCallAssetTestScene.h"

#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.h>
#include <AnimationGraphTools/AnimationGraphSourceMap.h>
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

// 프로그램의 번호와 문서의 노드를 잇는 표와, 편집기가 주는 서명이다(Docs/Design/AnimationGraph
// 21.4절, 21.6절).
namespace animation_graph_source_map_tests {

using namespace animation_graph_tools_test;

// 표와 함께 컴파일한 것이다. 프로그램을 따로 읽어 표와 맞춰 본다.
struct MappedProgram {
    explicit MappedProgram(GraphScene& source) noexcept
        : scene(source), map(source.env.Memory()), tables(source.env.Memory()) {
        ready = scene.Compile(&map).IsOk() &&
                ReadAnimationProgramTables(scene.program.View(), scene.env.assets.names, tables)
                    .IsOk() &&
                map.program == ContentHasher::Hash(scene.program.View());
    }

    // pose마다 표가 가리키는 노드의 타입이 프로그램의 것과 같은지다.
    bool PosesMatch() const noexcept {
        if (map.poses.Size() != tables.poses.Size()) {
            return false;
        }

        for (usize index = 0; index < map.poses.Size(); ++index) {
            const Name type = scene.Node(map.poses[index].node).type;
            if (type != scene.env.N(tables.nodeTypes[tables.poses[index].nodeType].key)) {
                return false;
            }
        }

        return true;
    }

    bool HasPose(Guid node, Guid graph = MainGraphId) const noexcept {
        usize count = 0;
        for (const AnimationSourceNode& pose : map.poses) {
            count += pose == AnimationSourceNode{graph, node} ? 1 : 0;
        }

        return count == 1;
    }

    const AnimationSourceNode& StateOf(usize machine, uint32 state) const noexcept {
        return map.states[map.machines[machine].firstState + state];
    }

    // machine의 전이 가운데 node에서 온 것이 하나고 target으로 가는지다.
    bool GoesTo(usize machine, Guid node, Guid target) const noexcept {
        const AnimationSourceMachine& entry = map.machines[machine];
        usize count = 0;
        bool matches = true;
        for (uint32 index = 0; index < entry.transitionCount; ++index) {
            const uint32 at = entry.firstTransition + index;
            if (map.transitions[at].node == node) {
                ++count;
                matches = StateOf(machine, tables.transitions[at].target).node == target;
            }
        }

        return count == 1 && matches;
    }

    // 핀의 값이 table에 있는지다.
    bool IsIn(AnimationValueTable table, Guid node, StringView pin) const noexcept {
        const AnimationSourceValue* const value = map.FindValue(node, scene.env.N(pin));
        return value != nullptr && value->value.Table() == table;
    }

    GraphScene& scene;
    AnimationGraphSourceMap map;
    AnimationProgramTables tables;
    bool ready = false;
};

bool IsEmptyMap(const AnimationGraphSourceMap& map) noexcept {
    return map.poses.IsEmpty() && map.blends.IsEmpty() && map.firstInputNames.IsEmpty() &&
           map.inputNames.IsEmpty() && map.machines.IsEmpty() && map.states.IsEmpty() &&
           map.transitions.IsEmpty() && map.values.IsEmpty() && map.program == ContentHash();
}

// --- 노드와 값 ---

// 블렌드의 번호는 그래프의 블렌드 안에서 센다. 클립과 자세만 받는 노드에는 없다.
TEST(AnimationGraphSourceMap_BlendsOfNodes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid clip{1, 1};
    const Guid firstBlend{2, 1};
    const Guid secondBlend{2, 2};
    GraphScene scene(env);
    scene.AddAsset(AnimationReferenceKind::Clip, clip);
    scene.AddAsset(AnimationReferenceKind::Blend, firstBlend, AnimationPoseSpace::Pose, 2);
    scene.AddAsset(AnimationReferenceKind::Blend, secondBlend, AnimationPoseSpace::Pose, 2);
    const Guid outer = scene.Add(AnimationTwoWayBlendNodeKey);
    const Guid inner = scene.Add(AnimationTwoWayBlendNodeKey);
    const Guid playsSecond = scene.Add(AnimationBlendNodeKey, env.BlendAsset(secondBlend));
    const Guid playsFirst = scene.Add(AnimationBlendNodeKey, env.BlendAsset(firstBlend));
    const Guid playsClip = scene.Add(AnimationClipNodeKey, env.ClipAsset(clip));
    scene.Connect(playsSecond, "Pose", outer, "A");
    scene.Connect(inner, "Pose", outer, "B");
    scene.Connect(playsFirst, "Pose", inner, "A");
    scene.Connect(playsClip, "Pose", inner, "B");
    scene.Connect(outer, "Pose", scene.Add(AnimationOutputNodeKey), "Result");

    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready && mapped.PosesMatch());
    REQUIRE(mapped.map.blends.Size() == mapped.map.poses.Size());
    for (usize index = 0; index < mapped.map.poses.Size(); ++index) {
        const Guid node = mapped.map.poses[index].node;
        const Optional<uint32> expected = node == playsFirst    ? Optional<uint32>(0u)
                                          : node == playsSecond ? Optional<uint32>(1u)
                                                                : Optional<uint32>();
        CHECK(mapped.map.blends[index] == expected);
    }
}

// 화면에 보이는 이름이고 프로그램의 입력 순서다. 자세 입력이 하나면 이름이 없다.
TEST(AnimationGraphSourceMap_InputNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    AnimationSelectByNameProperties properties(env.Memory());
    REQUIRE(properties.names.TryPushBack(env.N("Walk")) &&
            properties.names.TryPushBack(env.N("Run")));
    const Guid select = scene.Add(AnimationSelectByNameNodeKey, env.Save(properties));
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", select, "Pose1");
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", select, "Pose0");
    scene.Connect(blend, "Pose", select, "Default");
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", blend, "A");
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", blend, "B");
    scene.Connect(select, "Pose", scene.Add(AnimationOutputNodeKey), "Result");

    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready && mapped.map.firstInputNames.Size() == mapped.map.poses.Size());
    for (uint32 index = 0; index < mapped.map.poses.Size(); ++index) {
        const Guid node = mapped.map.poses[index].node;
        const Span<const String> names = mapped.map.InputNames(index);
        if (node == select) {
            REQUIRE(names.Size() == 3);
            CHECK(names[0].View() == "Default" && names[1].View() == "Walk" &&
                  names[2].View() == "Run");
        } else if (node == blend) {
            REQUIRE(names.Size() == 2);
            CHECK(names[0].View() == "A" && names[1].View() == "B");
        } else {
            CHECK(names.IsEmpty());
        }
    }

    CHECK(mapped.map.InputNames(static_cast<uint32>(mapped.map.poses.Size())).IsEmpty());
}

// 이어지지 않은 노드와 상수는 프로그램에 없다.
TEST(AnimationGraphSourceMap_PosesAndValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddParameter("Unused", AnimationValueType::Bool);
    scene.AddParameter("Speed", AnimationValueType::Float, 0.5f);
    scene.AddParameter("Move", AnimationValueType::Vec2);
    const Guid speed = scene.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid move = scene.Add("Animation.Parameter.Vec2", env.ParameterName("Move"));
    const Guid constant = scene.Add("Animation.Constant.Float", env.FloatValue(2.0f));
    // 출력이 둘인 노드의 뒤엣것만 쓴다.
    const Guid split = scene.Add("Animation.Break.Vec2");
    const Guid sum = scene.Add("Animation.Add.Float");
    const Guid product = scene.Add("Animation.Multiply.Float");
    scene.Connect(move, "Value", split, "Vector");
    scene.Connect(split, "Y", sum, "A");
    scene.Connect(speed, "Value", sum, "B");
    scene.Connect(sum, "Result", product, "A");
    scene.Connect(constant, "Value", product, "B");
    scene.AddWeightOutput(product, "Result");
    const Guid loosePose = scene.Add(AnimationReferencePoseNodeKey);
    const Guid looseValue = scene.Add("Animation.Add.Float");

    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready);
    CHECK(mapped.PosesMatch() && mapped.map.poses.Size() == 4);
    CHECK(!mapped.HasPose(loosePose));
    CHECK(mapped.map.machines.IsEmpty() && mapped.map.states.IsEmpty() &&
          mapped.map.transitions.IsEmpty());

    // 파라미터 둘, 나눈 것 둘, 더하기, 곱하기다.
    CHECK(mapped.map.values.Size() == 6);
    CHECK(mapped.IsIn(AnimationValueTable::Parameter, speed, "Value") &&
          mapped.map.FindValue(speed, env.N("Value"))->value.Index() == 1);
    CHECK(mapped.IsIn(AnimationValueTable::Parameter, move, "Value") &&
          mapped.map.FindValue(move, env.N("Value"))->value.Index() == 2);
    REQUIRE(mapped.IsIn(AnimationValueTable::Result, split, "X") &&
            mapped.IsIn(AnimationValueTable::Result, split, "Y"));
    CHECK(mapped.map.FindValue(speed, env.N("Value"))->type == AnimationValueType::Float &&
          mapped.map.FindValue(move, env.N("Value"))->type == AnimationValueType::Vec2 &&
          mapped.map.FindValue(split, env.N("Y"))->type == AnimationValueType::Float);
    CHECK(mapped.map.FindValue(split, env.N("Y"))->value.Index() ==
          mapped.map.FindValue(split, env.N("X"))->value.Index() + 1);
    CHECK(mapped.IsIn(AnimationValueTable::Result, sum, "Result") &&
          mapped.IsIn(AnimationValueTable::Result, product, "Result"));
    CHECK(mapped.map.FindValue(constant, env.N("Value")) == nullptr &&
          mapped.map.FindValue(looseValue, env.N("Result")) == nullptr &&
          mapped.map.FindValue(sum, env.N("A")) == nullptr &&
          mapped.map.FindValue(Guid{}, env.N("Value")) == nullptr);
}

// 표가 가리키는 자리에서 읽은 값이 그 핀의 값이다.
TEST(AnimationGraphSourceMap_ValuesAreWhereTheMapSays) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddParameter("Speed", AnimationValueType::Float, 0.5f);
    const Guid speed = scene.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid sum = scene.Add("Animation.Add.Float");
    const Guid product = scene.Add("Animation.Multiply.Float");
    scene.Connect(speed, "Value", sum, "A");
    scene.SetPin(sum, "B", env.FloatValue(1.0f));
    scene.Connect(sum, "Result", product, "A");
    scene.SetPin(product, "B", env.FloatValue(0.25f));
    scene.AddWeightOutput(product, "Result");
    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready);
    const auto data = scene.Load();
    AnimationValueEvaluator evaluator(env.Memory());
    REQUIRE(data && evaluator.Initialize(data));
    evaluator.BeginUpdate(AnimationValueUpdate());
    evaluator.EvaluateInputs(data->program->Poses()[1]);
    const auto read = [&](Guid node, StringView pin) noexcept {
        const AnimationSourceValue* const value = mapped.map.FindValue(node, env.N(pin));
        CHECK(value != nullptr);
        return value != nullptr ? evaluator.Value(value->value).AsFloat() : 0.0f;
    };
    CHECK(read(speed, "Value") == 0.5f && read(sum, "Result") == 1.5f &&
          read(product, "Result") == 0.375f);
}

// 접은 그래프 안의 노드는 그 그래프의 것으로 적는다.
TEST(AnimationGraphSourceMap_CollapsedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddParameter("Speed", AnimationValueType::Float, 0.5f);
    const Guid speed = scene.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    scene.Connect(speed, "Value", collapsed, "Amount");
    scene.AddWeightOutput(collapsed, "Total");
    const GraphScene::Collapsed inner =
        scene.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Guid sum = scene.AddTo(InnerGraphId, "Animation.Add.Float", Array<uint8>(env.Memory()));
    scene.ConnectIn(InnerGraphId, inner.entry, "Amount", sum, "A");
    scene.ConnectIn(InnerGraphId, sum, "Result", inner.exit, "Total");
    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready);
    CHECK(mapped.PosesMatch() && mapped.map.values.Size() == 2);
    const AnimationSourceValue* const inside = mapped.map.FindValue(sum, env.N("Result"));
    const AnimationSourceValue* const outside = mapped.map.FindValue(speed, env.N("Value"));
    REQUIRE(inside != nullptr && outside != nullptr);
    CHECK(inside->source.graph == InnerGraphId && outside->source.graph == MainGraphId);
}

// --- 상태 기계 ---

// 별칭에서 나가는 전이도 하나고, 끈 전이는 없다. 분기점은 상태에 든다.
TEST(AnimationGraphSourceMap_StatesAndTransitions) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const Guid graph = scene.machine.graph;
    AnimationStateTransitionProperties off;
    off.disabled = true;
    (void)scene.Go(graph, scene.run.node, scene.idle.node, off);
    const auto junction = scene.AddJunction(graph, "Split");
    const auto jump = scene.AddState(graph, "Jump");
    const Guid some[] = {scene.idle.node, scene.run.node};
    const auto shared = scene.Go(graph, scene.AddAlias(graph, some), junction.node);
    const auto onward = scene.Go(graph, junction.node, jump.node, {}, TestCondition::AlwaysTrue);
    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready);
    CHECK(mapped.PosesMatch() && mapped.HasPose(scene.machine.node));
    REQUIRE(mapped.map.machines.Size() == 1);
    const AnimationSourceMachine& machine = mapped.map.machines[0];
    CHECK(machine.source == (AnimationSourceNode{MainGraphId, scene.machine.node}));
    CHECK(machine.firstState == 0 && machine.stateCount == 4 && machine.firstTransition == 0 &&
          machine.transitionCount == 3);
    REQUIRE(mapped.map.states.Size() == 4 && mapped.map.transitions.Size() == 3);
    for (const AnimationSourceNode& state : mapped.map.states) {
        CHECK(state.graph == graph);
    }

    for (const AnimationSourceNode& transition : mapped.map.transitions) {
        CHECK(transition.graph == graph);
    }

    CHECK(mapped.GoesTo(0, scene.go.node, scene.run.node) &&
          mapped.GoesTo(0, shared.node, junction.node) && mapped.GoesTo(0, onward.node, jump.node));
}

// 상태 안에 다른 상태 기계가 있어도 범위가 섞이지 않는다.
TEST(AnimationGraphSourceMap_NestedMachines) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    const auto deep = scene.AddEmptyState(scene.machine.graph, "Deep");
    (void)scene.Go(scene.machine.graph, scene.run.node, deep.node);
    const auto inner = scene.AddMachine("Inner", deep.graph);
    scene.ConnectIn(deep.graph, inner.node, "Pose", deep.result, "Result");
    const auto rest = scene.AddState(inner.graph, "Rest");
    const auto turn = scene.AddState(inner.graph, "Turn");
    const auto spin = scene.Go(inner.graph, rest.node, turn.node);
    scene.Enter(inner, rest.node);
    const MappedProgram mapped(scene);
    REQUIRE(mapped.ready);
    CHECK(mapped.PosesMatch());
    REQUIRE(mapped.map.machines.Size() == 2);
    const AnimationSourceMachine& outside = mapped.map.machines[0];
    const AnimationSourceMachine& inside = mapped.map.machines[1];
    CHECK(outside.source.node == scene.machine.node && outside.stateCount == 3 &&
          outside.transitionCount == 2);
    CHECK(inside.source == (AnimationSourceNode{deep.graph, inner.node}));
    CHECK(inside.firstState == 3 && inside.stateCount == 2 && inside.firstTransition == 2 &&
          inside.transitionCount == 1);
    CHECK(mapped.StateOf(1, 0) == (AnimationSourceNode{inner.graph, rest.node}) ||
          mapped.StateOf(1, 1) == (AnimationSourceNode{inner.graph, rest.node}));
    CHECK(mapped.GoesTo(1, spin.node, turn.node) &&
          mapped.GoesTo(0, scene.go.node, scene.run.node));
}

// --- 컴파일러 ---

// 표를 청해도 바이트가 같고, 실패하면 앞서 채운 표도 비운다.
TEST(AnimationGraphSourceMap_DoesNotChangeTheProgram) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    REQUIRE(scene.Compile());
    const Array<uint8> plain = asset_test::Copy(env.Memory(), scene.program.View());
    AnimationGraphSourceMap map(env.Memory());
    REQUIRE(scene.Compile(&map));
    CHECK(asset_test::SameBytes(plain.View(), scene.program.View()) && !map.poses.IsEmpty());
    const ContentHash before = map.program;

    // 이어지지 않은 노드는 프로그램을 바꾸지 않고, 속성은 바꾼다.
    (void)scene.Add(AnimationReferencePoseNodeKey);
    REQUIRE(scene.Compile(&map));
    CHECK(map.program == before);
    AnimationStateMachineProperties properties;
    properties.name = env.N("Renamed");
    scene.Node(scene.machine.node).properties.bytes = env.Save(properties);
    REQUIRE(scene.Compile(&map));
    CHECK(!(map.program == before));

    scene.Node(scene.machine.node).type = env.N("Game.Missing");
    CHECK(!scene.Compile(&map) && IsEmptyMap(map));
}

TEST(AnimationGraphSourceMap_OutOfMemory) {
    ToolsEnv env;
    REQUIRE(env.ready);
    TwoStateDocument scene(env);
    REQUIRE(scene.Compile());
    const AnimationGraphCompileInput input{scene.document,
                                           scene.parameters.View(),
                                           scene.assets.View(),
                                           env.documentNodes.Registry(),
                                           env.documentNodes.Catalog(),
                                           GraphAssetId};
    test::NFailAllocator failing(env.Memory());
    // 표만 실패하는 할당기를 쓴다. 나머지의 실패는
    // AnimationGraphCompile_EveryAllocationFailureIsReported가 본다.
    uint64 attempts = 0;
    {
        AnimationGraphSourceMap map(failing);
        failing.DisableFailure();
        REQUIRE(CompileAnimationGraph(input, env.Memory(), scene.diagnostics, scene.program, &map));
        attempts = failing.Attempts();
    }

    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        AnimationGraphSourceMap map(failing);
        failing.FailOnAttempt(attempt);
        const auto compiled =
            CompileAnimationGraph(input, env.Memory(), scene.diagnostics, scene.program, &map);
        CHECK(!compiled && compiled.Error() == ErrorCode::OutOfMemory);
        CHECK(scene.program.IsEmpty() && IsEmptyMap(map));
    }
}

// --- 에셋 ---

// 입력 pose name을 그대로 내는 그래프를 target에 넣는다.
void PutInput(CallAssetScene& scene, usize target, StringView name) noexcept {
    ToolsEnv& env = scene.env;
    GraphScene content(env);
    const Guid input = content.Add(AnimationInputPoseNodeKey, InputPoseName(env, name));
    content.Connect(input, "Pose", content.Add(AnimationOutputNodeKey), "Result");
    scene.PutInto(scene.graphs[target], content);
}

// asset이 called를 입력 Base로 부른다.
void PutCaller(CallAssetScene& scene, usize called) noexcept {
    ToolsEnv& env = scene.env;
    constexpr StringView Inputs[] = {"Base"};
    GraphScene content(env);
    const Guid call =
        content.Add(AnimationCallGraphNodeKey, CallOf(env, CallAssetScene::GuidOf(called), Inputs));
    content.Connect(content.Add(AnimationReferencePoseNodeKey), "Pose", call, "Base");
    content.Connect(call, CallOutputPin, content.Add(AnimationOutputNodeKey), "Result");
    scene.Put(content);
}

Result<void> UpdateWith(CallAssetScene& scene,
                        const AnimationGraphAssetCompileOptions& options) noexcept {
    scene.diagnostics.items.Clear();
    return UpdateAnimationGraphProgram(scene.Registry(), scene.Access(), scene.asset.object,
                                       scene.env.documentNodes, scene.env.Memory(),
                                       scene.diagnostics, options);
}

// 에셋에서 읽은 재생 자료의 해시가 표의 것과 같다. 불린 그래프는 자기 것을 갖는다.
TEST(AnimationGraphSourceMap_MatchesTheLoadedProgram) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    PutInput(scene, called, "Base");
    PutCaller(scene, called);
    REQUIRE(scene.SyncAll() && scene.UpdateOf(scene.graphs[called]));
    AnimationGraphSourceMap map(scene.env.Memory());
    AnimationGraphAssetCompileOptions options;
    options.sourceMap = &map;
    REQUIRE(UpdateWith(scene, options));
    AnimationGraphData data(scene.env.Memory());
    REQUIRE(scene.ReadData(data) && data.graphs.Size() == 1);
    CHECK(map.poses.Size() == data.program->Poses().Size());
#if ROCKS_WITH_EDITOR_DATA
    CHECK(map.program == data.programHash && !(data.programHash == ContentHash()));
    CHECK(!(data.graphs[0]->programHash == data.programHash));
#endif
}

// 고치는 중인 그래프는 마지막으로 적용한 서명으로 부른다.
TEST(AnimationGraphAppliedSignature_ReplacesTheDocument) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    PutInput(scene, called, "Base");
    PutCaller(scene, called);
    REQUIRE(scene.SyncAll());
    AnimationGraphSignature applied(scene.env.Memory());
    REQUIRE(scene.Signature(called, applied) && scene.Update());

    // 입력의 이름을 바꾸는 중이다.
    PutInput(scene, called, "Renamed");
    REQUIRE(scene.SyncAll());
    CHECK(!scene.Update() && !scene.diagnostics.items.IsEmpty());
    const AnimationGraphAppliedSignature held[] = {{CallAssetScene::IdOf(called), &applied}};
    AnimationGraphAssetCompileOptions options;
    options.appliedSignatures = held;
    CHECK(UpdateWith(scene, options) && scene.diagnostics.items.IsEmpty());

    // 다른 그래프의 서명은 쓰지 않는다.
    const AnimationGraphAppliedSignature other[] = {{CallAssetScene::IdOf(called + 1), &applied}};
    options.appliedSignatures = other;
    CHECK(!UpdateWith(scene, options));

    // 문서는 맞지만 적용한 것이 다르면 적용한 것으로 진단한다.
    AnimationGraphSignature renamed(scene.env.Memory());
    REQUIRE(scene.Signature(called, renamed));
    PutInput(scene, called, "Base");
    REQUIRE(scene.SyncAll() && scene.Update());
    const AnimationGraphAppliedSignature stale[] = {{CallAssetScene::IdOf(called), &renamed}};
    options.appliedSignatures = stale;
    CHECK(!UpdateWith(scene, options));
}

// 파라미터도 적용한 것을 쓴다.
TEST(AnimationGraphAppliedSignature_ReplacesTheParameters) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    ToolsEnv& env = scene.env;
    const usize called = scene.AddGraph();
    const auto put = [&](StringView name, AnimationValueType type) noexcept {
        GraphScene content(env);
        content.AddParameter(name, type);
        content.AddReferenceOutput();
        scene.PutInto(scene.graphs[called], content);
        return scene.SyncAll();
    };
    constexpr CallPin Pins[] = {{"Speed", AnimationValueType::Float}};
    GraphScene content(env);
    const Guid call = content.Add(AnimationCallGraphNodeKey,
                                  CallOf(env, CallAssetScene::GuidOf(called), {}, Pins));
    content.Connect(call, CallOutputPin, content.Add(AnimationOutputNodeKey), "Result");
    scene.Put(content);
    REQUIRE(put("Speed", AnimationValueType::Float));
    AnimationGraphSignature applied(env.Memory());
    REQUIRE(scene.Signature(called, applied) && scene.Update());
    const AnimationGraphAppliedSignature held[] = {{CallAssetScene::IdOf(called), &applied}};
    AnimationGraphAssetCompileOptions options;
    options.appliedSignatures = held;

    // 형식을 바꾸는 중이거나 지운 중이다.
    REQUIRE(put("Speed", AnimationValueType::Bool));
    CHECK(!scene.Update());
    CHECK(UpdateWith(scene, options) && scene.diagnostics.items.IsEmpty());
    REQUIRE(put("Pace", AnimationValueType::Float));
    CHECK(!scene.Update());
    CHECK(UpdateWith(scene, options) && scene.diagnostics.items.IsEmpty());
}

// 깊이는 적용한 서명이 뭐라 하든 지금 문서에서 잰다.
TEST(AnimationGraphAppliedSignature_DepthComesFromTheDocument) {
    constexpr usize Count = AnimationMaxCallDepth + 1;
    static_assert(Count <= CallAssetScene::MaxGraphs);
    CallAssetScene scene;
    REQUIRE(scene.ready);
    for (usize index = 0; index < Count; ++index) {
        CHECK(scene.AddGraph() == index);
    }

    for (usize index = 0; index < Count; ++index) {
        const Guid next[] = {CallAssetScene::GuidOf(index + 1)};
        const bool calls = index + 1 < Count && index != 0;
        scene.PutCalls(scene.graphs[index], calls ? Span<const Guid>(next) : Span<const Guid>());
    }

    const Guid first[] = {CallAssetScene::GuidOf(0)};
    scene.PutCalls(scene.asset, first);
    REQUIRE(scene.SyncAll());
    AnimationGraphSignature applied(scene.env.Memory());
    REQUIRE(scene.Signature(0, applied) && applied.callDepth == 0);
    const Guid second[] = {CallAssetScene::GuidOf(1)};
    scene.PutCalls(scene.graphs[0], second);
    REQUIRE(scene.SyncAll());
    const AnimationGraphAppliedSignature held[] = {{CallAssetScene::IdOf(0), &applied}};
    AnimationGraphAssetCompileOptions options;
    options.appliedSignatures = held;
    CHECK(!UpdateWith(scene, options));
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::CallTooDeep));
}

// 자기를 부르는지는 적용한 서명이 뭐라 하든 지금 문서에서 본다.
TEST(AnimationGraphAppliedSignature_RecursionComesFromTheDocument) {
    CallAssetScene scene;
    REQUIRE(scene.ready);
    const usize called = scene.AddGraph();
    const Guid toCalled[] = {CallAssetScene::GuidOf(called)};
    const Guid self[] = {AssetGuid(GraphPackageId)};
    scene.PutCalls(scene.asset, toCalled);
    scene.PutCalls(scene.graphs[called], {});
    REQUIRE(scene.SyncAll());
    AnimationGraphSignature applied(scene.env.Memory());
    REQUIRE(scene.Signature(called, applied) && !applied.recursive);
    scene.PutCalls(scene.graphs[called], self);
    REQUIRE(scene.SyncAll());
    const AnimationGraphAppliedSignature held[] = {{CallAssetScene::IdOf(called), &applied}};
    AnimationGraphAssetCompileOptions options;
    options.appliedSignatures = held;
    CHECK(!UpdateWith(scene, options));
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::RecursiveGraph));
}

} // namespace animation_graph_source_map_tests
