#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationBlendSampleProperties.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationMultiBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByNameProperties.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTwoWayBlendProperties.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>

// 진단 코드마다 그 코드만 나오는 문서 하나다(Docs/Design/AnimationGraph 13.11절).
namespace animation_graph_diagnostic_tests {

using namespace animation_graph_tools_test;

void EvaluateProbe(AnimationValueContext&, const void*, Span<const AnimationValueSlot>,
                   Span<AnimationValueSlot>) noexcept {
}

// Record의 머리에서 struct의 버전이 있는 자리다(Serialization/Record.h).
constexpr usize RecordSchemaVersionOffset = 28;

constexpr AnimationNodePin ProbePins[] = {
    AnimationOutputPin("Result", AnimationPinType::Float),
};

AnimationNodeType ProbeNode(StringView key) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.pins = ProbePins;
    type.evaluate = &EvaluateProbe;
    type.displayName = "Probe";
    return type;
}

Result<void> MigrateProbe(const nodegraph::NodeMigrationInput&,
                          nodegraph::NodeMigrationResult& out) noexcept {
    out.schemaVersion = 2;
    return Result<void>::Success();
}

TEST(AnimationGraphDiagnostics_WrongDomain) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    scene.document.domain = env.N("Material");
    CHECK(scene.FailsOnlyWith(Code::WrongDomain));
}

TEST(AnimationGraphDiagnostics_BrokenDocument) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    // 없는 노드를 가리키는 간선은 문서의 불변식 위반이다. 번호는 공통 층의 것이다.
    scene.Connect(Guid{9, 9}, "Pose", scene.Add(AnimationTwoWayBlendNodeKey), "A");
    const auto compiled = scene.Compile();
    CHECK(!compiled && compiled.Error() == ErrorCode::InvalidArgument);
    REQUIRE(!scene.diagnostics.items.IsEmpty());
    CHECK(scene.diagnostics.items[0].code < static_cast<uint32>(Code::WrongDomain));
}

TEST(AnimationGraphDiagnostics_NodeTypes) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid missing = scene.Add("Game.Missing");
        scene.AddWeightOutput(missing, "Result");
        CHECK(scene.FailsOnlyWith(Code::UnknownNodeType, missing));
    }

    AnimationNodeType condition = ProbeNode("Test.Condition");
    condition.placement = AnimationNodePlacement::Conditions;
    REQUIRE(env.nodes.Register(condition, ModuleLease()));
    AnimationNodeType newer = ProbeNode("Test.Newer");
    newer.version = 2;
    newer.migrate = &MigrateProbe;
    REQUIRE(env.nodes.Register(newer, ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    {
        GraphScene scene(env);
        const Guid old = scene.Add("Test.Newer");
        scene.Node(old).typeSchemaVersion = 1;
        scene.AddWeightOutput(old, "Result");
        CHECK(scene.FailsOnlyWith(Code::NodeVersionMismatch, old));
    }

    {
        // 빌드보다 새 노드는 문서의 불변식(GI13)이 먼저 막는다.
        GraphScene scene(env);
        const Guid future = scene.Add("Test.Newer");
        scene.Node(future).typeSchemaVersion = 3;
        scene.AddWeightOutput(future, "Result");
        CHECK(!scene.Compile());
        REQUIRE(!scene.diagnostics.items.IsEmpty());
        CHECK(scene.diagnostics.items[0].code < static_cast<uint32>(Code::WrongDomain));
    }

    GraphScene scene(env);
    const Guid node = scene.Add("Test.Condition");
    scene.AddWeightOutput(node, "Result");
    CHECK(scene.FailsOnlyWith(Code::NodeNotAllowed, node));
}

TEST(AnimationGraphDiagnostics_Outputs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        (void)scene.Add(AnimationReferencePoseNodeKey);
        CHECK(scene.FailsOnlyWith(Code::MissingOutput));
    }

    // 어느 노드가 먼저인지는 id가 정하므로 모두에 알린다. 셋이어도 노드마다 하나다.
    GraphScene scene(env);
    const Guid first = scene.Add(AnimationOutputNodeKey);
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", first, "Result");
    const Guid second = scene.Add(AnimationOutputNodeKey);
    CHECK(scene.FailsOnlyAt(Code::DuplicateOutput, {{first}, {second}}));
    const Guid third = scene.Add(AnimationOutputNodeKey);
    CHECK(scene.FailsOnlyAt(Code::DuplicateOutput, {{first}, {second}, {third}}));
}

// 노드의 id는 만들 때 임의로 정해진다. 순서를 뒤집어도 표시되는 노드가 같다.
TEST(AnimationGraphDiagnostics_ClashesDoNotDependOnIds) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const bool isReversed : {false, true}) {
        const auto addPair = [&](GraphScene& scene, StringView type, const Array<uint8>& one,
                                 const Array<uint8>& other, Guid(&out)[2]) noexcept {
            scene.SetNextId(isReversed ? 200 : 100);
            out[0] = scene.Add(type, one);
            scene.SetNextId(isReversed ? 100 : 200);
            out[1] = scene.Add(type, other);
            scene.SetNextId(300);
        };

        Guid pair[2];
        {
            GraphScene scene(env);
            const Array<uint8> none(env.Memory());
            addPair(scene, AnimationOutputNodeKey, none, none, pair);
            scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", pair[0], "Result");
            CHECK(scene.FailsOnlyAt(Code::DuplicateOutput, {{pair[0]}, {pair[1]}}));
        }

        GraphScene scene(env);
        addPair(scene, AnimationSavePoseNodeKey, env.SavedPoseName("Base"),
                env.SavedPoseName("base"), pair);
        scene.AddReferenceOutput();
        CHECK(scene.FailsOnlyAt(Code::DuplicateSavedPose, {{pair[0]}, {pair[1]}}));
    }
}

TEST(AnimationGraphDiagnostics_PoseInputs) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid output = scene.Add(AnimationOutputNodeKey);
        CHECK(scene.FailsOnlyWith(Code::MissingPoseInput, output));
        // 비어 있는 재경유에 이은 것도 같다.
        scene.Connect(scene.Add(nodegraph::RerouteNodeTypeName), nodegraph::ReroutePinOut, output,
                      "Result");
        CHECK(scene.FailsOnlyWith(Code::MissingPoseInput, output));
        CHECK(scene.diagnostics.items[0].pin == env.N("Result"));
    }

    GraphScene scene(env);
    const Guid pose = scene.Add(AnimationReferencePoseNodeKey);
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(pose, "Pose", blend, "A");
    scene.Connect(pose, "Pose", blend, "B");
    scene.Connect(blend, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    CHECK(scene.FailsOnlyWith(Code::PoseOutputShared, pose));
}

TEST(AnimationGraphDiagnostics_Cycles) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid first = scene.Add("Animation.Add.Float");
        const Guid second = scene.Add("Animation.Add.Float");
        scene.Connect(first, "Result", second, "A");
        scene.Connect(second, "Result", first, "A");
        // 고리에 이어지기만 한 노드에는 알리지 않는다.
        scene.Connect(scene.Add("Animation.Add.Float"), "Result", first, "B");
        scene.AddWeightOutput(second, "Result");
        CHECK(scene.FailsOnlyAt(Code::Cycle, {{first}, {second}}));
    }

    {
        // 노드를 나눠 쓰는 고리 둘이다. 어느 길로 먼저 가든 모두 표시된다.
        GraphScene scene(env);
        const Guid shared = scene.Add("Animation.Add.Float");
        const Guid inner = scene.Add("Animation.Add.Float");
        const Guid outer = scene.Add("Animation.Add.Float");
        scene.Connect(inner, "Result", shared, "A");
        scene.Connect(outer, "Result", shared, "B");
        scene.Connect(shared, "Result", inner, "A");
        scene.Connect(inner, "Result", outer, "A");
        scene.AddWeightOutput(shared, "Result");
        CHECK(scene.FailsOnlyAt(Code::Cycle, {{shared}, {inner}, {outer}}));
    }

    // 저장한 자세가 자기를 읽는다. 문서의 간선으로는 순환이 아니다. 고리 밖에서 읽는 노드에는
    // 알리지 않는다.
    GraphScene scene(env);
    const Guid save = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Loop"));
    const Guid inside = scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("Loop"));
    const Guid blend = scene.Add(AnimationTwoWayBlendNodeKey);
    scene.Connect(inside, "Pose", blend, "A");
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", blend, "B");
    scene.Connect(blend, "Pose", save, "Pose");
    scene.Connect(scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName("Loop")), "Pose",
                  scene.Add(AnimationOutputNodeKey), "Result");
    CHECK(scene.FailsOnlyAt(Code::SavedPoseCycle, {{save}, {inside}, {blend}}));
}

// 재경유만으로 된 순환은 접힌 그래프를 편 뒤에만 생긴다. 편집한 그래프 하나 안에서는 문서의
// 불변식이 막는다.
TEST(AnimationGraphDiagnostics_RerouteCycleThroughACollapsedGraph) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    const Guid outside = scene.Add(nodegraph::RerouteNodeTypeName);
    scene.Connect(collapsed, "Out", outside, nodegraph::ReroutePinIn);
    scene.Connect(outside, nodegraph::ReroutePinOut, collapsed, "In");
    scene.AddWeightOutput(outside, nodegraph::ReroutePinOut);

    const GraphScene::Collapsed inner = scene.AddCollapsed(collapsed, InnerGraphId, "In", "Out");
    const Guid inside =
        scene.AddTo(InnerGraphId, nodegraph::RerouteNodeTypeName, Array<uint8>(env.Memory()));
    scene.ConnectIn(InnerGraphId, inner.entry, "In", inside, nodegraph::ReroutePinIn);
    scene.ConnectIn(InnerGraphId, inside, nodegraph::ReroutePinOut, inner.exit, "Out");

    // 고리 위의 노드 모두에, 저마다 자기 그래프의 자리로 난다.
    CHECK(scene.FailsOnlyAt(Code::Cycle, {{collapsed}, {outside}, {inside, InnerGraphId}}));
}

// 접힌 노드의 출력을 자기 입력에 이으면 안의 노드가 순환이다. 연결이 조용히 사라지지 않는다.
TEST(AnimationGraphDiagnostics_CollapsedNodeFeedsItself) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    const Guid collapsed = scene.Add(nodegraph::CollapsedNodeTypeName);
    const GraphScene::Collapsed inner = scene.AddCollapsed(collapsed, InnerGraphId, "In", "Out");
    const Guid sum = scene.AddTo(InnerGraphId, "Animation.Add.Float", Array<uint8>(env.Memory()));
    scene.ConnectIn(InnerGraphId, inner.entry, "In", sum, "A");
    scene.ConnectIn(InnerGraphId, sum, "Result", inner.exit, "Out");
    scene.Connect(collapsed, "Out", collapsed, "In");
    scene.AddWeightOutput(collapsed, "Out");
    CHECK(scene.FailsOnlyWith(Code::Cycle, sum, InnerGraphId));
}

TEST(AnimationGraphDiagnostics_PropertiesAndPinValues) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        // 다른 버전의 struct로 적은 Record다. 다른 struct의 Record는 문서의 불변식(GI13)이 막는다.
        GraphScene scene(env);
        Array<uint8> record = env.FloatValue(1.0f);
        ++record[RecordSchemaVersionOffset];
        const Guid constant = scene.Add("Animation.Constant.Float", record);
        scene.AddWeightOutput(constant, "Value");
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, constant));
    }

    GraphScene scene(env);
    const Guid sum = scene.Add("Animation.Add.Float");
    scene.SetPin(sum, "A", env.SavedPoseName("Wrong"));
    scene.AddWeightOutput(sum, "Result");
    CHECK(scene.FailsOnlyWith(Code::InvalidPinValue, sum));
    CHECK(scene.diagnostics.items[0].pin == env.N("A"));
}

// 프로그램에 적을 수 없을 만큼 긴 이름이다. 상한까지는 된다.
TEST(AnimationGraphDiagnostics_LongNames) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const usize bytes : {usize{AnimationMaxNameBytes}, usize{AnimationMaxNameBytes} + 1}) {
        const bool fits = bytes == AnimationMaxNameBytes;
        // 이름의 글자 수에는 따로 상한이 있어(UTF-16 단위 1,023) 한 글자가 여러 바이트인 글로 쓴다.
        constexpr StringView Wide = "가";
        StringBuilder<> text(env.Memory());
        while (text.View().ByteCount() < bytes) {
            const bool hasRoom = bytes - text.View().ByteCount() >= Wide.ByteCount();
            REQUIRE(text.TryAppend(hasRoom ? Wide : StringView("x")));
        }

        AnimationGraphValue value;
        value.name = env.N(text.View());
        REQUIRE(!value.name.IsNone());
        const auto fails = [&](GraphScene& scene, Code code, Guid node) noexcept {
            return fits ? scene.Compile().IsOk() : scene.FailsOnlyWith(code, node);
        };
        const auto compare = [&](GraphScene& scene, Guid equal) noexcept {
            const Guid weight = scene.Add("Animation.Convert.BoolToFloat");
            scene.Connect(equal, "Result", weight, "Value");
            scene.AddWeightOutput(weight, "Result");
        };
        {
            GraphScene scene(env);
            scene.AddReferenceOutput();
            scene.AddParameter(text.View(), AnimationValueType::Float);
            CHECK(fails(scene, Code::InvalidParameter, Guid{}));
        }

        {
            GraphScene scene(env);
            scene.AddReferenceOutput();
            scene.AddParameter("Style", AnimationValueType::Name);
            scene.parameters[0].defaultValue.name = value.name;
            CHECK(fails(scene, Code::InvalidParameter, Guid{}));
        }

        {
            GraphScene scene(env);
            const Guid equal = scene.Add("Animation.Equal.Name");
            scene.SetPin(equal, "A", env.Save(value));
            compare(scene, equal);
            CHECK(fails(scene, Code::InvalidPinValue, equal));
        }

        GraphScene scene(env);
        const Guid constant = scene.Add("Animation.Constant.Name", env.Save(value));
        const Guid equal = scene.Add("Animation.Equal.Name");
        scene.Connect(constant, "Value", equal, "A");
        compare(scene, equal);
        CHECK(fails(scene, Code::InvalidProperties, constant));
    }
}

TEST(AnimationGraphDiagnostics_PinConnections) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid integer = scene.Add("Animation.Constant.Int");
        const Guid sum = scene.Add("Animation.Add.Float");
        scene.Connect(integer, "Value", sum, "B");
        scene.AddWeightOutput(sum, "Result");
        CHECK(scene.FailsOnlyWith(Code::TypeMismatch, sum));
        CHECK(scene.diagnostics.items[0].pin == env.N("B"));
    }

    // 없어진 핀은 고아 핀으로 남고 간선도 남는다.
    GraphScene scene(env);
    const Guid constant = scene.Add("Animation.Constant.Float");
    const Guid sum = scene.Add("Animation.Add.Float");
    nodegraph::RetainedPin retained(env.Memory());
    retained.key = env.N("Old");
    retained.lastType = static_cast<uint32>(AnimationPinType::Float);
    REQUIRE(scene.Node(sum).retainedPins.TryPushBack(Move(retained)));
    scene.Connect(constant, "Value", sum, "Old");
    scene.AddWeightOutput(sum, "Result");
    CHECK(scene.FailsOnlyWith(Code::RetainedPinConnected, sum));
    CHECK(scene.diagnostics.items[0].pin == env.N("Old"));
}

TEST(AnimationGraphDiagnostics_Parameters) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const auto read = [&](GraphScene& scene, StringView name) noexcept {
        const Guid node = scene.Add("Animation.Parameter.Float", env.ParameterName(name));
        scene.AddWeightOutput(node, "Value");
        return node;
    };
    {
        GraphScene scene(env);
        const Guid node = read(scene, "Missing");
        CHECK(scene.FailsOnlyWith(Code::UnknownParameter, node));
    }

    {
        // 이름을 고르지 않았다.
        GraphScene scene(env);
        const Guid node = read(scene, "");
        CHECK(scene.FailsOnlyWith(Code::UnknownParameter, node));
    }

    {
        GraphScene scene(env);
        scene.AddParameter("Speed", AnimationValueType::Int);
        const Guid node = read(scene, "Speed");
        CHECK(scene.FailsOnlyWith(Code::ParameterTypeMismatch, node));
    }

    {
        GraphScene scene(env);
        scene.AddReferenceOutput();
        scene.AddParameter("", AnimationValueType::Float);
        CHECK(scene.FailsOnlyWith(Code::InvalidParameter));
    }

    {
        GraphScene scene(env);
        scene.AddReferenceOutput();
        scene.AddParameter("Speed", AnimationValueType::Float);
        scene.parameters[0].defaultValue.x = platform::BitCast<float>(0x7F800000u);
        CHECK(scene.FailsOnlyWith(Code::InvalidParameter));
        CHECK(scene.diagnostics.items[0].pin == env.N("Speed"));
    }

    {
        GraphScene scene(env);
        scene.AddReferenceOutput();
        scene.AddParameter("Speed", AnimationValueType::Float);
        scene.AddParameter("SPEED", AnimationValueType::Int);
        CHECK(scene.FailsOnlyWith(Code::DuplicateParameter));
    }

    GraphScene scene(env);
    scene.AddReferenceOutput();
    for (uint32 index = 0; index <= AnimationMaxParameters; ++index) {
        scene.AddParameter("Speed", AnimationValueType::Float);
    }

    CHECK(scene.FailsOnlyWith(Code::TooManyParameters));
}

TEST(AnimationGraphDiagnostics_Assets) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid clip{1, 1};
    const auto play = [&](GraphScene& scene, Guid asset) noexcept {
        const Guid node = scene.Add(AnimationClipNodeKey, env.ClipAsset(asset));
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        return node;
    };
    {
        GraphScene scene(env);
        const Guid node = play(scene, Guid{});
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, node));
    }

    {
        // 같은 id의 다른 종류로는 맞지 않는다.
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Blend, clip);
        const Guid node = play(scene, clip);
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, node));
    }

    {
        // 설정을 읽는 노드도 같은 까닭을 한 번만 알린다.
        GraphScene scene(env);
        const Guid node = scene.Add("Animation.Curve", env.CurveAsset(clip));
        scene.AddWeightOutput(node, "Result");
        CHECK(scene.FailsOnlyWith(Code::UnresolvedAsset, node));
    }

    {
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Clip, clip, AnimationPoseSpace::Pose, 0, false);
        const Guid node = play(scene, clip);
        CHECK(scene.FailsOnlyWith(Code::SkeletonMismatch, node));
    }

    // 가산 클립을 보통 자세 자리에 이었다.
    GraphScene scene(env);
    scene.AddAsset(AnimationReferenceKind::Clip, clip, AnimationPoseSpace::LocalAdditive);
    (void)play(scene, clip);
    const auto compiled = scene.Compile();
    CHECK(!compiled);
    REQUIRE(scene.diagnostics.items.Size() == 1);
    CHECK(scene.diagnostics.items[0].code == static_cast<uint32>(Code::AdditiveMismatch));
}

TEST(AnimationGraphDiagnostics_BlendAxisUnusedIsAWarning) {
    ToolsEnv env;
    REQUIRE(env.ready);
    const Guid blend{2, 1};
    for (const uint32 axes : {1u, 2u}) {
        GraphScene scene(env);
        scene.AddAsset(AnimationReferenceKind::Blend, blend, AnimationPoseSpace::Pose, axes);
        const Guid node = scene.Add(AnimationBlendNodeKey, env.BlendAsset(blend));
        scene.Connect(scene.Add("Animation.Constant.Float"), "Value", node, "Y");
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        REQUIRE(scene.Compile());
        CHECK(!scene.program.IsEmpty());
        CHECK(axes == 1 ? scene.HasOnly(Code::BlendAxisUnused, node, MainGraphId,
                                        nodegraph::GraphDiagnosticSeverity::Warning)
                        : scene.diagnostics.items.IsEmpty());
    }

    // 표본 노드도 같다.
    AnimationBlendSampleProperties sample;
    sample.blend = {blend};
    GraphScene scene(env);
    scene.AddAsset(AnimationReferenceKind::Blend, blend, AnimationPoseSpace::Pose, 1);
    const Guid node = scene.Add(AnimationBlendSampleNodeKey, env.Save(sample));
    scene.Connect(scene.Add("Animation.Constant.Float"), "Value", node, "Y");
    scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    REQUIRE(scene.Compile());
    CHECK(scene.HasOnly(Code::BlendAxisUnused, node, MainGraphId,
                        nodegraph::GraphDiagnosticSeverity::Warning));
}

// 속성에서 핀을 만드는 노드의 속성이 틀렸다.
TEST(AnimationGraphDiagnostics_PropertiesOfDescribedPins) {
    ToolsEnv env;
    REQUIRE(env.ready);
    for (const uint32 count : {0u, 65u}) {
        // 핀을 정할 수 없으면 문서의 불변식(GI13)이 먼저 막는다.
        AnimationMultiBlendProperties properties;
        properties.inputCount = count;
        GraphScene scene(env);
        const Guid node = scene.Add(AnimationMultiBlendNodeKey, env.Save(properties));
        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        CHECK(!scene.Compile());
        REQUIRE(!scene.diagnostics.items.IsEmpty());
        CHECK(scene.diagnostics.items[0].node == node &&
              scene.diagnostics.items[0].code < static_cast<uint32>(Code::WrongDomain));
    }

    {
        // 이름이 겹치면 뒤의 입력을 고를 수 없다.
        AnimationSelectByNameProperties properties(env.Memory());
        REQUIRE(properties.names.TryPushBack(env.N("Walk")) &&
                properties.names.TryPushBack(env.N("walk")));
        GraphScene scene(env);
        const Guid node = scene.Add(AnimationSelectByNameNodeKey, env.Save(properties));
        for (const StringView pin : {"Default", "Pose0", "Pose1"}) {
            scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", node, pin);
        }

        scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));
    }

    // 커브의 이름을 고르지 않았다. 가중의 핀은 없다.
    AnimationTwoWayBlendProperties properties;
    properties.weight.source = AnimationWeightSource::Curve;
    GraphScene scene(env);
    const Guid node = scene.Add(AnimationTwoWayBlendNodeKey, env.Save(properties));
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", node, "A");
    scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", node, "B");
    scene.Connect(node, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));
}

TEST(AnimationGraphDiagnostics_SavedPoses) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        scene.AddReferenceOutput();
        const Guid save = scene.Add(AnimationSavePoseNodeKey);
        CHECK(scene.FailsOnlyWith(Code::EmptySavedPoseName, save));
    }

    {
        GraphScene scene(env);
        scene.AddReferenceOutput();
        const Guid first = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("Base"));
        const Guid second = scene.Add(AnimationSavePoseNodeKey, env.SavedPoseName("base"));
        CHECK(scene.FailsOnlyAt(Code::DuplicateSavedPose, {{first}, {second}}));
    }

    for (const StringView name : {StringView(""), StringView("Missing")}) {
        GraphScene scene(env);
        const Guid use = scene.Add(AnimationUsePoseNodeKey, env.SavedPoseName(name));
        scene.Connect(use, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        CHECK(scene.FailsOnlyWith(Code::UnknownSavedPose, use));
    }
}

TEST(AnimationGraphDiagnostics_Slots) {
    ToolsEnv env;
    REQUIRE(env.ready);
    {
        GraphScene scene(env);
        const Guid slot = scene.Add(AnimationSlotNodeKey, env.SlotName(""));
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", slot, "Source");
        scene.Connect(slot, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        CHECK(scene.FailsOnlyWith(Code::EmptySlotName, slot));
    }

    for (const StringView name : {StringView("Face"), StringView("body")}) {
        GraphScene scene(env);
        const Guid first = scene.Add(AnimationSlotNodeKey, env.SlotName("Body"));
        const Guid second = scene.Add(AnimationSlotNodeKey, env.SlotName(name));
        scene.Connect(scene.Add(AnimationReferencePoseNodeKey), "Pose", first, "Source");
        scene.Connect(first, "Pose", second, "Source");
        scene.Connect(second, "Pose", scene.Add(AnimationOutputNodeKey), "Result");
        REQUIRE(scene.Compile());
        CHECK(!scene.program.IsEmpty());
        CHECK(name == "Face" ? scene.diagnostics.items.IsEmpty()
                             : scene.HasOnlyAt(Code::DuplicateSlot, {{first}, {second}},
                                               nodegraph::GraphDiagnosticSeverity::Warning));
    }
}

// --- 설정 함수가 로드할 때만 실패하는 노드 ---

int32 SettingsCalls = 0;

Result<void> ReadOnlyOnce(AnimationSettingsReader&, void*) noexcept {
    return ++SettingsCalls == 1 ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

TEST(AnimationGraphDiagnostics_InternalErrorWhenTheProgramCannotBeReadBack) {
    ToolsEnv env;
    REQUIRE(env.ready);
    AnimationNodeType type = ProbeNode("Test.OnlyOnce");
    type.properties = &GeneratedType<AnimationCurveProperties>::Schema;
    type.settingsSize = 4;
    type.settingsAlign = 4;
    type.readSettings = &ReadOnlyOnce;
    REQUIRE(env.nodes.Register(type, ModuleLease()));
    REQUIRE(env.documentNodes.Update());
    GraphScene scene(env);
    const Guid node = scene.Add("Test.OnlyOnce");
    scene.AddWeightOutput(node, "Result");
    SettingsCalls = 0;
    CHECK(scene.FailsOnlyWith(Code::InternalError));

    // 처음부터 실패하면 노드의 속성을 알린다.
    SettingsCalls = 1;
    CHECK(scene.FailsOnlyWith(Code::InvalidProperties, node));
}

TEST(AnimationGraphDiagnostics_ProgramTooLarge) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    // 이름 하나가 1 KB에 가까운 상수로 프로그램을 1 MB 넘게 만든다.
    constexpr uint32 Count = 1100;
    constexpr usize NameBytes = 1000;
    Guid last;
    for (uint32 index = 0; index < Count; ++index) {
        StringBuilder<> name(env.Memory());
        REQUIRE(name.TryAppendFormat("N{0}x", index));
        while (name.View().ByteCount() < NameBytes) {
            REQUIRE(name.TryAppend("x"));
        }

        AnimationGraphValue value;
        value.name = env.N(name.View());
        REQUIRE(!value.name.IsNone());
        const Guid select = scene.Add("Animation.Select.Name");
        scene.SetPin(select, "True", env.Save(value));
        if (index > 0) {
            scene.Connect(last, "Result", select, "False");
        }

        last = select;
    }

    const Guid equal = scene.Add("Animation.Equal.Name");
    scene.Connect(last, "Result", equal, "A");
    const Guid weight = scene.Add("Animation.Convert.BoolToFloat");
    scene.Connect(equal, "Result", weight, "Value");
    scene.AddWeightOutput(weight, "Result");
    CHECK(scene.FailsOnlyWith(Code::ProgramTooLarge));
}

TEST(AnimationGraphDiagnostics_StaleCatalogIsNotReady) {
    ToolsEnv env;
    REQUIRE(env.ready);
    GraphScene scene(env);
    scene.AddReferenceOutput();
    REQUIRE(env.nodes.Register(ProbeNode("Test.Later"), ModuleLease()));
    const auto stale = scene.Compile();
    CHECK(!stale && stale.Error() == ErrorCode::NotReady);
    CHECK(scene.diagnostics.items.IsEmpty());
    REQUIRE(env.documentNodes.Update());
    CHECK(scene.Compile());
}

} // namespace animation_graph_diagnostic_tests
