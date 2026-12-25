#include "AnimationGraphSumNode.h"
#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/Nodes/AnimationMapRangeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMapRangeProperties.h>
#include <TestSupport/NFailAllocator.h>

// 문서를 프로그램으로 바꾸는 시험이다(Docs/Design/AnimationGraph 13.7절).
namespace animation_graph_compile_tests {

using namespace animation_graph_tools_test;

TEST(AnimationGraphCompile_SmallestGraph) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    REQUIRE(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
    const auto data = scene.Load();
    REQUIRE(data);
    const AnimationGraphProgram& program = *data->program;
    CHECK(program.Commands().IsEmpty());
    REQUIRE(program.Poses().Size() == 2);
    CHECK(program.Poses()[0].kind == AnimationNodeKind::Output);
    CHECK(program.Poses()[1].space == AnimationPoseSpace::Pose);
}

TEST(AnimationGraphCompile_ValuesComeFromPinsParametersAndConstants) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddParameter("Unused", AnimationValueType::Vec3);
    scene.AddParameter("Speed", AnimationValueType::Float, 0.5f);
    const Guid speed = scene.Add("Animation.Parameter.Float", env.ParameterName("speed"));
    const Guid constant = scene.Add("Animation.Constant.Float", env.FloatValue(2.0f));
    const Guid sum = scene.Add("Animation.Add.Float");
    const Guid product = scene.Add("Animation.Multiply.Float");
    scene.Connect(speed, "Value", sum, "A");
    scene.Connect(constant, "Value", sum, "B");
    scene.Connect(sum, "Result", product, "A");
    scene.SetPin(product, "B", env.FloatValue(3.0f));
    scene.AddWeightOutput(product, "Result");
    // (0.5 + 2) * 3
    CHECK(scene.Weight() == 7.5f);

    // 쓰지 않는 파라미터도 순서대로 들어간다.
    const auto data = scene.Load();
    REQUIRE(data);
    REQUIRE(data->program->Parameters().Size() == 2);
    CHECK(data->program->Parameters()[0].name == env.N("Unused"));
    CHECK(data->program->Parameters()[0].type == AnimationValueType::Vec3);
    CHECK(data->program->FindParameter(env.N("Speed")) == 1);
}

// 핀에 적지 않은 값은 서술의 기본값이다. 곱하기의 B는 1에서 시작한다.
TEST(AnimationGraphCompile_UnsetPinsUseTheDescriptorDefaults) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid product = scene.Add("Animation.Multiply.Float");
    scene.SetPin(product, "A", env.FloatValue(4.0f));
    scene.AddWeightOutput(product, "Result");
    CHECK(scene.Weight() == 4.0f);
}

// 같은 값의 상수는 한 자리를 쓴다.
TEST(AnimationGraphCompile_EqualConstantsAreShared) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid first = scene.Add("Animation.Add.Float");
    const Guid second = scene.Add("Animation.Add.Float");
    scene.SetPin(first, "A", env.FloatValue(2.0f));
    scene.SetPin(first, "B", env.FloatValue(2.0f));
    scene.Connect(first, "Result", second, "A");
    scene.SetPin(second, "B", env.FloatValue(2.0f));
    scene.AddWeightOutput(second, "Result");
    CHECK(scene.Weight() == 6.0f);
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->Constants().Size() == 1);
    CHECK(data->program->Commands().Size() == 2);
}

// 0과 -0은 비교하면 같지만 나누면 부호가 다르다. 자리를 함께 쓰지 않는다.
TEST(AnimationGraphCompile_ZeroAndNegativeZeroStayApart) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid sum = scene.Add("Animation.Add.Float");
    scene.SetPin(sum, "A", env.FloatValue(0.0f));
    scene.SetPin(sum, "B", env.FloatValue(-0.0f));
    scene.AddWeightOutput(sum, "Result");
    REQUIRE(scene.Compile());
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->Constants().Size() == 2);
}

TEST(AnimationGraphCompile_MapRange) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Case {
        float value;
        float inMin;
        float inMax;
        float clamped;
        float open;
    };

    // 나가는 범위는 늘 10에서 20이다.
    const Case cases[] = {
        {3.0f, 2.0f, 4.0f, 15.0f, 15.0f},
        {5.0f, 2.0f, 4.0f, 20.0f, 25.0f},
        {1.0f, 2.0f, 4.0f, 10.0f, 5.0f},
        // 뒤집힌 범위다.
        {3.5f, 4.0f, 2.0f, 12.5f, 12.5f},
        {5.0f, 4.0f, 2.0f, 10.0f, 5.0f},
        // 폭이 없으면 최대부터 끝, 그 아래는 처음이다.
        {2.0f, 2.0f, 2.0f, 20.0f, 20.0f},
        {1.5f, 2.0f, 2.0f, 10.0f, 10.0f},
        {9.0f, 2.0f, 2.0f, 20.0f, 20.0f},
    };
    for (const Case& each : cases) {
        for (const bool clamp : {true, false}) {
            AnimationMapRangeProperties properties;
            properties.clamp = clamp;
            GraphScene scene(env);
            const Guid map = scene.Add("Animation.MapRange", env.Save(properties));
            scene.SetPin(map, "Value", env.FloatValue(each.value));
            scene.SetPin(map, "InMin", env.FloatValue(each.inMin));
            scene.SetPin(map, "InMax", env.FloatValue(each.inMax));
            scene.SetPin(map, "OutMin", env.FloatValue(10.0f));
            scene.SetPin(map, "OutMax", env.FloatValue(20.0f));
            scene.AddWeightOutput(map, "Result");
            CHECK(scene.Weight() == (clamp ? each.clamped : each.open));
        }
    }
}

// 여러 출력 가운데 이은 것의 값을 읽는다.
TEST(AnimationGraphCompile_ReadsTheConnectedOutput) {
    ToolsEnv env;
    REQUIRE(env.ready);
    struct Part {
        StringView pin;
        float expected;
    };

    for (const Part& part : {Part{"X", 1.5f}, Part{"Y", 2.5f}, Part{"Z", 3.5f}}) {
        GraphScene scene(env);
        const Guid parts = scene.Add("Animation.Break.Vec3");
        scene.SetPin(parts, "Vector", env.FloatValue(1.5f, 2.5f, 3.5f));
        scene.AddWeightOutput(parts, part.pin);
        CHECK(scene.Weight() == part.expected);
    }
}

TEST(AnimationGraphCompile_ReroutesPassValuesThrough) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid constant = scene.Add("Animation.Constant.Float", env.FloatValue(2.0f));
    const Guid first = scene.Add(nodegraph::RerouteNodeTypeName);
    const Guid second = scene.Add(nodegraph::RerouteNodeTypeName);
    scene.Connect(constant, "Value", first, nodegraph::ReroutePinIn);
    scene.Connect(first, nodegraph::ReroutePinOut, second, nodegraph::ReroutePinIn);
    scene.AddWeightOutput(second, nodegraph::ReroutePinOut);
    CHECK(scene.Weight() == 2.0f);
}

// 한 사슬의 여러 자리에서 갈라져도 끝은 같다.
TEST(AnimationGraphCompile_ReroutesCanFork) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool connected : {true, false}) {
        GraphScene scene(env);
        Guid reroutes[3];
        for (usize index = 0; index < 3; ++index) {
            reroutes[index] = scene.Add(nodegraph::RerouteNodeTypeName);
            if (index > 0) {
                scene.Connect(reroutes[index - 1], nodegraph::ReroutePinOut, reroutes[index],
                              nodegraph::ReroutePinIn);
            }
        }

        if (connected) {
            scene.Connect(scene.Add("Animation.Constant.Float", env.FloatValue(3.0f)), "Value",
                          reroutes[0], nodegraph::ReroutePinIn);
        }

        const Guid product = scene.Add("Animation.Multiply.Float");
        const Guid sum = scene.Add("Animation.Add.Float");
        scene.Connect(reroutes[2], nodegraph::ReroutePinOut, product, "A");
        scene.Connect(reroutes[0], nodegraph::ReroutePinOut, product, "B");
        scene.Connect(product, "Result", sum, "A");
        scene.Connect(reroutes[1], nodegraph::ReroutePinOut, sum, "B");
        scene.SetPin(product, "A", env.FloatValue(4.0f));
        scene.SetPin(product, "B", env.FloatValue(5.0f));
        scene.SetPin(sum, "B", env.FloatValue(6.0f));
        scene.AddWeightOutput(sum, "Result");
        // 끝이 비었으면 핀마다 자기 값을 쓴다.
        CHECK(scene.Weight() == (connected ? 12.0f : 26.0f));
    }
}

// 접힌 노드의 핀에 적은 값은 안쪽 핀에 적은 값보다 먼저다.
TEST(AnimationGraphCompile_CollapsedDefaultPassesThroughReroutes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    scene.SetPin(collapsed, "Amount", env.FloatValue(5.0f));
    scene.AddWeightOutput(collapsed, "Total");
    const GraphScene::Collapsed inner =
        scene.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Array<uint8> none(env.Memory());
    const Guid reroute = scene.AddTo(InnerGraphId, nodegraph::RerouteNodeTypeName, none);
    const Guid product = scene.AddTo(InnerGraphId, "Animation.Multiply.Float", none);
    scene.ConnectIn(InnerGraphId, inner.entry, "Amount", reroute, nodegraph::ReroutePinIn);
    scene.ConnectIn(InnerGraphId, reroute, nodegraph::ReroutePinOut, product, "B");
    scene.ConnectIn(InnerGraphId, product, "Result", inner.exit, "Total");
    scene.SetPin(product, "A", env.FloatValue(1.0f));
    scene.SetPin(product, "B", env.FloatValue(6.0f));
    CHECK(scene.Weight() == 5.0f);
}

// 비어 있는 재경유를 거친 입력은 핀에 적은 값, 서술의 기본값 순서다.
TEST(AnimationGraphCompile_EmptyRerouteValueOrder) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool pin : {true, false}) {
        GraphScene scene(env);
        const Guid product = scene.Add("Animation.Multiply.Float");
        const Guid reroute = scene.Add(nodegraph::RerouteNodeTypeName);
        scene.SetPin(product, "A", env.FloatValue(1.0f));
        scene.Connect(reroute, nodegraph::ReroutePinOut, product, "B");
        if (pin) {
            scene.SetPin(product, "B", env.FloatValue(6.0f));
        }

        scene.AddWeightOutput(product, "Result");
        CHECK(scene.Weight() == (pin ? 6.0f : 1.0f));
    }
}

// 결과가 쓰지 않는 노드는 프로그램에 없고, 그 노드의 오류도 알리지 않는다.
TEST(AnimationGraphCompile_UnusedNodesAreIgnored) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    REQUIRE(scene.Compile());
    Array<uint8> expected(env.Memory());
    REQUIRE(expected.TryAppend(scene.program.View()));

    (void)scene.Add("Game.Missing");
    const Guid clip = scene.Add(AnimationClipNodeKey);
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(clip, "Pose", blend, "A");
    REQUIRE(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
    CHECK(asset_test::SameBytes(expected.View(), scene.program.View()));
}

// 자세 하나를 닿지 않은 노드와 함께 쓰는 것은 괜찮다.
TEST(AnimationGraphCompile_PoseSharedWithAnUnusedNode) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid pose = scene.Add(AnimationReferencePoseNodeKey);
    scene.Connect(pose, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    scene.Connect(pose, "Pose", scene.Add(AnimationTwoWayBlendNodeKey), "A");
    CHECK(scene.Compile());
}

// 만든 순서와 id가 달라도 모양이 같으면 같은 바이트다.
TEST(AnimationGraphCompile_NodeIdsAndOrderDoNotMatter) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto build = [&](GraphScene& scene, bool reversed) noexcept {
        scene.AddParameter("Speed", AnimationValueType::Float, 1.0f);
        Guid ids[5];
        const StringView types[] = {"Animation.Parameter.Float", "Animation.Add.Float",
                                    "Animation.Multiply.Float", AnimationReferencePoseNodeKey,
                                    AnimationTwoWayBlendNodeKey};
        for (usize step = 0; step < 5; ++step) {
            const usize index = reversed ? 4 - step : step;
            ids[index] = index == 0 ? scene.Add(types[0], env.ParameterName("Speed"))
                                    : scene.Add(types[index]);
        }

        const Guid other = scene.Add(AnimationReferencePoseNodeKey);
        const Guid output = scene.Add(AnimationOutputNodeKey);
        scene.Connect(ids[0], "Value", ids[1], "A");
        scene.Connect(ids[0], "Value", ids[2], "A");
        scene.Connect(ids[1], "Result", ids[2], "B");
        scene.Connect(ids[2], "Result", ids[4], "Weight");
        scene.Connect(ids[3], "Pose", ids[4], "A");
        scene.Connect(other, "Pose", ids[4], "B");
        scene.Connect(ids[4], "Pose", output, "Result");
    };
    GraphScene first(env);
    GraphScene second(env);
    build(first, false);
    build(second, true);
    REQUIRE(first.Compile() && second.Compile());
    CHECK(asset_test::SameBytes(first.program.View(), second.program.View()));
}

TEST(AnimationGraphCompile_SavedPoseIsReadTwice) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid save = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Base"));
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", save, "Pose");
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("Base")), "Pose", blend,
                  "A");
    scene.Connect(scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("BASE")), "Pose", blend,
                  "B");
    scene.Connect(blend, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    REQUIRE(scene.Compile());
    const auto data = scene.Load();
    REQUIRE(data);
    const Span<const AnimationPoseNode> poses = data->program->Poses();
    REQUIRE(poses.Size() == 6);
    // 저장은 읽는 노드가 모두 나온 뒤에 온다.
    CHECK(poses[4].kind == AnimationNodeKind::SavePose);
    for (const uint32 reader : {2u, 3u}) {
        CHECK(poses[reader].kind == AnimationNodeKind::UsePose);
        REQUIRE(poses[reader].poses.Size() == 1);
        CHECK(poses[reader].poses[0] == 4);
    }
}

// 읽는 노드가 없는 저장은 프로그램에 없다.
TEST(AnimationGraphCompile_UnreadSavedPoseIsDropped) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    (void)scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Unused"));
    REQUIRE(scene.Compile());
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->Poses().Size() == 2);
}

TEST(AnimationGraphCompile_AssetsAndPoseSpaces) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid clip{1, 1};
    const Guid additive{1, 2};
    const Guid blendAsset{2, 1};
    GraphScene scene(env);
    scene.AddAsset(AnimationReferenceKind::Clip, clip);
    scene.AddAsset(AnimationReferenceKind::Clip, additive, AnimationPoseSpace::MeshAdditive);
    scene.AddAsset(AnimationReferenceKind::Blend, blendAsset, AnimationPoseSpace::Pose, 2);
    const Guid mix = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(scene.Add(AnimationClipNodeKey, env.ClipAsset(clip)), "Pose", mix, "A");
    scene.Connect(scene.Add(AnimationBlendNodeKey, env.BlendAsset(blendAsset)), "Pose", mix, "B");
    const Guid additiveMix = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(scene.Add(AnimationClipNodeKey, env.ClipAsset(additive)), "Pose", additiveMix,
                  "A");
    scene.Connect(scene.Add(AnimationAdditiveIdentityNodeKey), "Pose", additiveMix, "B");
    const Guid apply = scene.Add(AnimationApplyAdditiveNodeKey);
    scene.Connect(mix, "Pose", apply, "Base");
    scene.Connect(additiveMix, "Pose", apply, "Additive");
    scene.Connect(apply, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    REQUIRE(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->References().Size() == 3);
    CHECK(data->program->References()[1].asset == additive);
    uint32 meshAdditive = 0;
    uint32 anyAdditive = 0;
    for (const AnimationPoseNode& pose : data->program->Poses()) {
        meshAdditive += pose.space == AnimationPoseSpace::MeshAdditive ? 1 : 0;
        anyAdditive += pose.space == AnimationPoseSpace::AnyAdditive ? 1 : 0;
    }

    CHECK(meshAdditive == 2 && anyAdditive == 1);
}

TEST(AnimationGraphCompile_CollapsedGraphs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    const Guid constant = scene.Add("Animation.Constant.Float", env.FloatValue(2.0f));
    scene.Connect(constant, "Value", collapsed, "Amount");
    scene.AddWeightOutput(collapsed, "Total");

    const GraphScene::Collapsed inner =
        scene.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Guid sum = scene.AddTo(InnerGraphId, "Animation.Add.Float", Array<uint8>(env.Memory()));
    scene.ConnectIn(InnerGraphId, inner.entry, "Amount", sum, "A");
    scene.ConnectIn(InnerGraphId, sum, "Result", inner.exit, "Total");
    scene.SetPin(sum, "B", env.FloatValue(0.5f));
    CHECK(scene.Weight() == 2.5f);

    // 안쪽 노드의 진단은 안쪽 그래프로 알린다.
    scene.Node(sum).type = env.N("Game.Missing");
    CHECK(scene.FailsOnlyWith(Code::UnknownNodeType, sum, InnerGraphId));
}

TEST(AnimationGraphCompile_LongChains) {
    constexpr uint32 Count = 10000;
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        Guid last = scene.Add("Animation.Constant.Float", env.FloatValue(0.0f));
        StringView lastPin = "Value";
        const Array<uint8> one = env.FloatValue(1.0f);
        for (uint32 index = 0; index < Count; ++index) {
            const Guid next = scene.Add("Animation.Add.Float");
            scene.Connect(last, lastPin, next, "A");
            scene.SetPin(next, "B", one);
            last = next;
            lastPin = "Result";
        }

        scene.AddWeightOutput(last, lastPin);
        CHECK(scene.Weight() == static_cast<float>(Count));
    }

    GraphScene scene(env);
    Guid last = scene.Add(AnimationReferencePoseNodeKey);
    for (uint32 index = 0; index < Count; ++index) {
        const Guid next = scene.Add(AnimationTwoWayBlendNodeKey);
        scene.Connect(last, "Pose", next, "A");
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", next, "B");
        last = next;
    }

    scene.Connect(last, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    REQUIRE(scene.Compile());
    const auto data = scene.Load();
    REQUIRE(data);
    CHECK(data->program->Poses().Size() == 2 * Count + 2);
}

// 컴파일러가 하는 일을 모두 거치는 그래프를 만든다: 접힌 그래프, 재경유, 저장한 자세, 파라미터,
// 에셋, 설정, 속성에 따라 달라지는 핀, 이름 값.
void BuildEverything(GraphScene& scene) noexcept {
    ToolsEnv& env = scene.env;
    const Guid clip{1, 1};
    const Guid curve{3, 1};
    scene.AddAsset(AnimationReferenceKind::Clip, clip);
    scene.AddAsset(AnimationReferenceKind::Curve, curve);
    scene.AddParameter("Speed", AnimationValueType::Float, 0.5f);
    scene.AddParameter("Style", AnimationValueType::Name);
    const Guid speed = scene.Add("Animation.Parameter.Float", env.ParameterName("Speed"));
    const Guid style = scene.Add("Animation.Parameter.Name", env.ParameterName("Style"));
    const Guid read = scene.Add("Animation.Curve", env.CurveAsset(curve));
    scene.Connect(speed, "Value", read, "Value");
    const Guid equal = scene.Add("Animation.Equal.Name");
    AnimationGraphValue walk;
    walk.name = env.N("Walk");
    scene.Connect(style, "Value", equal, "A");
    scene.SetPin(equal, "B", env.Save(walk));
    const Guid number = scene.Add("Animation.Convert.BoolToFloat");
    scene.Connect(equal, "Result", number, "Value");
    const Guid sum = scene.Add(SumNodeKey, SumInputCount(env, 2));
    const Guid reroute = scene.Add(nodegraph::RerouteNodeTypeName);
    scene.Connect(read, "Result", reroute, nodegraph::ReroutePinIn);
    scene.Connect(reroute, nodegraph::ReroutePinOut, sum, "In0");
    scene.Connect(number, "Result", sum, "In1");

    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    scene.Connect(sum, "Result", collapsed, "Amount");
    const GraphScene::Collapsed inner =
        scene.AddCollapsed(collapsed, InnerGraphId, "Amount", "Total");
    const Guid product =
        scene.AddTo(InnerGraphId, "Animation.Multiply.Float", Array<uint8>(env.Memory()));
    scene.ConnectIn(InnerGraphId, inner.entry, "Amount", product, "A");
    scene.ConnectIn(InnerGraphId, product, "Result", inner.exit, "Total");
    scene.SetPin(product, "B", env.FloatValue(2.0f));

    const Guid save = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Base"));
    scene.Connect(scene.Add(AnimationClipNodeKey, env.ClipAsset(clip)), "Pose", save, "Pose");
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    for (const StringView pin : {StringView("A"), StringView("B")}) {
        scene.Connect(scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("Base")), "Pose", blend,
                      pin);
    }

    scene.Connect(collapsed, "Total", blend, "Weight");
    scene.Connect(blend, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
}

TEST(AnimationGraphCompile_EveryAllocationFailureIsReported) {
    ToolsEnv env;
    REQUIRE(env.ready);
    REQUIRE(env.nodes.Register(SumNode(), ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    GraphScene scene(env);
    BuildEverything(scene);
    REQUIRE(scene.Compile());
    CHECK(scene.diagnostics.items.IsEmpty());
    const AnimationGraphCompileInput input{scene.document,
                                           scene.parameters.View(),
                                           scene.assets.View(),
                                           env.documentNodes.Registry(),
                                           env.documentNodes.Catalog(),
                                           GraphAssetId};
    test::NFailAllocator failing(env.Memory());
    uint64 attempts = 0;
    {
        nodegraph::GraphDiagnosticList diagnostics(failing);
        Array<uint8> program(failing);
        failing.DisableFailure();
        REQUIRE(CompileAnimationGraph(input, failing, diagnostics, program));
        attempts = failing.Attempts();
    }

    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        nodegraph::GraphDiagnosticList diagnostics(failing);
        Array<uint8> program(failing);
        failing.FailOnAttempt(attempt);
        const auto compiled = CompileAnimationGraph(input, failing, diagnostics, program);
        CHECK(!compiled && compiled.Error() == ErrorCode::OutOfMemory);
        CHECK(program.IsEmpty() && diagnostics.items.IsEmpty());
    }
}

} // namespace animation_graph_compile_tests
