#include "AnimationGraphCallTestScene.h"

#include <AnimationGraph/AnimationPathName.h>

// 부르는 노드와 입력 pose를 로드가 확인하는 것이다(Docs/Design/AnimationGraph 19.3절).
namespace animation_program_call_tests {

using namespace animation_graph_play_test;

struct CallNames {
    StringView first = "Upper";
    StringView second = "Lower";
    StringView input = "Base";
    StringView otherInput = "Other";
    StringView parameter = "Speed";
    StringView machine = "Locomotion";
};

// 부르는 노드 둘, 입력 pose 둘, 파라미터 하나, 상태 기계 하나인 표다.
void FillTables(CallScene& scene, const CallNames& names) noexcept {
    (void)scene.Float(names.parameter, 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const AnimationValueRef half = scene.t.Constant(0.5f);
    (void)scene.Blend(2, 3, half);
    (void)scene.CallGraph(0, names.first, {{"A", 4}, {"B", 5}});
    (void)scene.CallGraph(0, names.second, {{"A", 6}});
    (void)scene.InputPose(names.input);
    (void)scene.InputPose(names.otherInput);
    (void)scene.machine.State("Only");
    MachineOptions options;
    options.name = names.machine;
    const uint32 inputs[] = {7};
    (void)scene.machine.Add(0, inputs, options);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    CHECK(scene.t.tables.references.TryPushBack(
        AnimationReference{AnimationReferenceKind::Graph, GraphGuid(0)}));
}

ErrorCode LinkNames(const CallNames& names) noexcept {
    CallScene scene;
    FillTables(scene, names);
    auto linked =
        LinkAnimationProgram(scene.t.tables, scene.nodes, scene.clips.names, scene.Memory());
    return linked ? ErrorCode::None : linked.Error();
}

TEST(AnimationProgramCall_ListsCallsAndInputs) {
    CallScene scene;
    FillTables(scene, CallNames());
    auto linked =
        LinkAnimationProgram(scene.t.tables, scene.nodes, scene.clips.names, scene.Memory());
    REQUIRE(linked);
    const AnimationGraphProgram& program = *linked.Value();
    REQUIRE(program.Calls().Size() == 2 && program.InputPoses().Size() == 2);
    const AnimationCallNode& call = program.Calls()[0];
    CHECK(call.pose == 2 && call.settings->name == scene.N("Upper") && call.settings->graph == 0);
    REQUIRE(call.settings->inputs.Size() == 2);
    CHECK(call.settings->inputs[1] == scene.N("B"));
    CHECK(program.Poses()[2].boundary == 0 && program.Poses()[3].boundary == 1);
    CHECK(program.InputPoses()[0].name == scene.N("Base") && program.InputPoses()[0].pose == 4);
    CHECK(program.Poses()[5].boundary == 1);
    CHECK(program.Poses()[1].boundary == NoAnimationBoundary);
    // 부르는 노드는 남은 시간의 후보다. 입력 pose는 아니다.
    REQUIRE(program.Players().Size() == 2);
    CHECK(program.Players()[0] == 2 && program.Players()[1] == 3);
}

TEST(AnimationProgramCall_RejectsBadNames) {
    CHECK(LinkNames(CallNames()) == ErrorCode::None);
    // 빈 이름은 설정을 읽을 때 걸린다.
    CHECK(LinkNames({.first = ""}) != ErrorCode::None);
    CHECK(LinkNames({.input = ""}) != ErrorCode::None);
    CHECK(LinkNames({.machine = ""}) != ErrorCode::None);
    // 이름은 대소문자를 가리지 않는다.
    CHECK(LinkNames({.second = "upper"}) == ErrorCode::CorruptData);
    CHECK(LinkNames({.otherInput = "BASE"}) == ErrorCode::CorruptData);
    // 입력 pose와 파라미터는 함께 핀이 된다. 부르는 노드와 입력은 겹쳐도 된다.
    CHECK(LinkNames({.parameter = "Base"}) == ErrorCode::CorruptData);
    CHECK(LinkNames({.first = "Base"}) == ErrorCode::None);
    CHECK(LinkNames({.first = "Upper/Aim"}) == ErrorCode::CorruptData);
    CHECK(LinkNames({.input = "Upper/Base"}) == ErrorCode::CorruptData);
    CHECK(LinkNames({.parameter = "Aim/Speed"}) == ErrorCode::CorruptData);
    CHECK(LinkNames({.machine = "Upper/Main"}) == ErrorCode::CorruptData);
}

TEST(AnimationProgramCall_InputsStayOutOfTransitionGraphs) {
    CallScene scene;
    const uint32 from = scene.Hold("From", 0.0f);
    const uint32 to = scene.Hold("To", 1.0f);
    const uint32 transition = scene.machine.Go(from, to, scene.always, WithGraph());
    scene.AddStates();
    scene.machine.SetGraph(transition, scene.InputPose("Base"));
    auto made = scene.Bind(scene.Memory());
    CHECK(!made && made.Error() == ErrorCode::CorruptData);
}

TEST(AnimationProgramCall_PinsFollowTheProperties) {
    CallScene scene;
    const AnimationNodeType& type = scene.nodes.Find(AnimationCallGraphNodeKey)->type;
    // 출력 핀의 키는 부르는 쪽이 정하는 이름과 겹칠 수 없다.
    REQUIRE(type.pins.Size() == 1);
    CHECK(HasAnimationPathSeparator(type.pins[0].key) && type.pins[0].displayName == "Pose");

    (void)scene.CallGraph(0, "Upper", {{"Pose", 0}, {"Base", 0}},
                          {{"Alpha", AnimationValueType::Float, scene.always},
                           {"Aims", AnimationValueType::Bool, scene.always}});
    const AnimationProgramRange properties = scene.t.tables.poses.Last().properties;
    AnimationNodePinList pins(scene.Memory());
    REQUIRE(CollectAnimationNodePins(
        type, scene.t.tables.properties.View().Slice(properties.first, properties.count),
        scene.Memory(), pins));
    REQUIRE(pins.View().Size() == 5);
    CHECK(pins.View()[1].key == "Pose" && pins.View()[1].type == AnimationPinType::Pose);
    CHECK(pins.View()[2].key == "Base" && pins.View()[2].input);
    CHECK(pins.View()[3].key == "Alpha" && pins.View()[3].type == AnimationPinType::Float);
    CHECK(pins.View()[4].type == AnimationPinType::Bool && pins.View()[4].input);

    // 입력 pose와 파라미터의 이름이 겹치면 핀을 만들 수 없다.
    (void)scene.CallGraph(0, "Upper", {{"Alpha", 0}},
                          {{"alpha", AnimationValueType::Float, scene.always}});
    const AnimationProgramRange repeated = scene.t.tables.poses.Last().properties;
    AnimationNodePinList rejected(scene.Memory());
    CHECK(!CollectAnimationNodePins(
        type, scene.t.tables.properties.View().Slice(repeated.first, repeated.count),
        scene.Memory(), rejected));
}

} // namespace animation_program_call_tests
