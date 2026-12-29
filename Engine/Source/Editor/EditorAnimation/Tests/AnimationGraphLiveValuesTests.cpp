#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveTestBench.h"

#include <Platform/PlatformMath.h>

// 도는 그래프의 상태가 노드와 선에 어떤 값과 글로 보이는지의 시험이다(Docs/Design/AnimationGraph
// 26.3절).
namespace animation_graph_live_values_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_live_test_support;

namespace {

using Frame = AnimationGraphLiveFrame;

// 결과와 pose 노드 하나다. 노드의 번호는 1이다.
struct NodeScene : LiveScene {
    explicit NodeScene(StringView key) noexcept {
        (void)AddPose(AnimationOutputNodeKey);
        node = AddPose(key);
        built = ready && Build();
    }

    // 노드가 weight로 돌며 playback을 진행했다고 적고 갱신한다.
    void Play(float weight, const Frame::Playback& playback) noexcept {
        frame.playbacks.Clear();
        CHECK(frame.playbacks.TryPushBack(playback));
        Run(1, weight).playback = 0;
        (void)Update();
    }

    Guid node{};
    bool built = false;
};

// 상태 셋과 분기점 하나, 전이 둘이 있는 상태 기계다. 번호는 멤버의 차례다.
struct MachineScene : LiveScene {
    MachineScene() noexcept {
        (void)AddPose(AnimationOutputNodeKey);
        machine = AddPose(AnimationStateMachineNodeKey);
        idle = Add(AnimationStateNodeKey);
        walk = Add(AnimationStateNodeKey);
        jump = Add(AnimationStateNodeKey);
        junction = Add(AnimationStateJunctionNodeKey);
        toWalk = Add(AnimationStateTransitionNodeKey);
        toJump = Add(AnimationStateTransitionNodeKey);
        // 끈 전이는 프로그램에 없다.
        disabled = Add(AnimationStateTransitionNodeKey);
        const Guid states[] = {idle, walk, jump, junction};
        const Guid transitions[] = {toWalk, toJump};
        AddMachine(machine, states, transitions);
        built = ready && Build();
        (void)Run(0, 1.0f);
        (void)Run(1, 1.0f);
    }

    void Stay(uint32 state, double seconds) noexcept {
        frame.machines.Clear();
        CHECK(
            frame.machines.TryPushBack({.machine = 0, .state = state, .seconds = seconds}).IsOk());
    }

    void Weigh(uint32 state, float weight) noexcept {
        CHECK(frame.states.TryPushBack({.machine = 0, .state = state, .weight = weight}).IsOk());
    }

    Guid machine, idle, walk, jump, junction, toWalk, toJump, disabled;
    bool built = false;
};

} // namespace

TEST(EditorAnimation_GraphLiveWeights) {
    NodeScene scene(AnimationReferencePoseNodeKey);
    REQUIRE(scene.built);
    (void)scene.Run(1, 0.454f);
    CHECK(scene.Update() && scene.Shows(scene.node, LiveKind::Running, 0.454f) &&
          scene.Says(scene.node, "45%"));

    // 가중이 0이어도 돌았으면 도는 노드다.
    (void)scene.Run(1, 0.0f);
    CHECK(scene.Update() && scene.Shows(scene.node, LiveKind::Running, 0.0f) &&
          scene.Says(scene.node, "0%"));
    // 넘거나 셀 수 없는 가중은 자른다.
    (void)scene.Run(1, 1.5f);
    CHECK(scene.Update() && scene.Says(scene.node, "100%"));
    (void)scene.Run(1, platform::PlatformMath::QuietNaN<float>());
    (void)scene.Update();
    CHECK(scene.Says(scene.node, "0%"));

    scene.frame.poses[1] = {};
    CHECK(scene.Update() && scene.Shows(scene.node, LiveKind::Idle) && scene.Says(scene.node, {}));
    CHECK(scene.values.Clear() && !scene.values.Clear());
    CHECK(scene.Shows(scene.node, LiveKind::None) && scene.Says(scene.node, {}));
}

// 보이는 자리의 값이 바뀔 때만 글의 번호가 바뀐다.
TEST(EditorAnimation_GraphLiveCaptionNumbers) {
    NodeScene scene(AnimationClipNodeKey);
    REQUIRE(scene.built);
    Frame::Playback clip;
    clip.position = 0.321;
    clip.length = 1.0667;
    scene.Play(0.451f, clip);
    CHECK(scene.Says(scene.node, "45%\n0.32 / 1.07s"));
    const uint32 first = scene.values.Activity(scene.node).caption;
    CHECK(first != 0);

    clip.position = 0.324;
    scene.Play(0.452f, clip);
    CHECK(scene.values.Activity(scene.node).caption == first &&
          scene.values.Activity(scene.node).level == 0.452f);
    clip.position = 0.33;
    scene.Play(0.452f, clip);
    const uint32 second = scene.values.Activity(scene.node).caption;
    CHECK(second != 0 && second != first && scene.Says(scene.node, "45%\n0.33 / 1.07s"));

    // 준비물을 다시 만들어도 앞에 준 번호를 다른 글에 쓰지 않는다.
    REQUIRE(scene.Build());
    clip.position = 0.5;
    scene.Play(0.452f, clip);
    const uint32 rebuilt = scene.values.Activity(scene.node).caption;
    CHECK(rebuilt != 0 && rebuilt != first && rebuilt != second);
}

TEST(EditorAnimation_GraphLivePlaybacks) {
    NodeScene scene(AnimationBlendNodeKey);
    REQUIRE(scene.built);
    Frame::Playback blend;
    blend.kind = AnimationReferenceKind::Blend;
    blend.position = 0.718;
    blend.length = 1.0;
    scene.Play(1.0f, blend);
    CHECK(scene.Says(scene.node, "100%\n72% played"));

    // 동기 그룹은 마지막 줄이다. 이끄는 재생이 바뀌면 글도 바뀐다.
    const auto group = scene.groups.Add(scene.names, scene.Intern("Locomotion"));
    REQUIRE(group);
    CHECK(scene.groups.Add(scene.names, scene.Intern("Feet")).Value() != group.Value() &&
          scene.groups.Add(scene.names, scene.Intern("Locomotion")).Value() == group.Value());
    blend.syncGroup = group.Value();
    blend.leadsSync = true;
    scene.Play(1.0f, blend);
    CHECK(scene.Says(scene.node, "100%\n72% played\nLocomotion (leader)"));
    blend.leadsSync = false;
    scene.Play(1.0f, blend);
    CHECK(scene.Says(scene.node, "100%\n72% played\nLocomotion"));
}

// 가장 큰 입력은 노드의 가중에서 차지하는 몫으로 보인다.
TEST(EditorAnimation_GraphLiveTopInputs) {
    NodeScene scene(AnimationSelectByNameNodeKey);
    // 문서에는 없는 이름이다. 도는 프로그램의 것을 보인다.
    scene.NameInput("Default");
    scene.NameInput("Walk");
    REQUIRE(scene.built && scene.Build());
    Frame::Pose& pose = scene.Run(1, 0.5f);
    pose.inputCount = 2;
    pose.topInput = 1;
    pose.topInputWeight = 0.4f;
    CHECK(scene.Update() && scene.Says(scene.node, "50%\nWalk 80%"));
    pose.topInput = 0;
    CHECK(scene.Update() && scene.Says(scene.node, "50%\nDefault 80%"));
    pose.topInputWeight = 0.75f;
    CHECK(scene.Update() && scene.Says(scene.node, "50%\nDefault 100%"));

    // 몫을 말할 수 없거나 핀과 입력의 짝을 모르면 그 줄이 없다.
    pose.weight = 0.0f;
    CHECK(scene.Update() && scene.Says(scene.node, "0%"));
    pose.weight = 0.5f;
    pose.inputCount = 3;
    CHECK(scene.Update() && scene.Says(scene.node, "50%"));

    // 둘을 섞기만 하는 노드에는 없다.
    NodeScene blend(AnimationTwoWayBlendNodeKey);
    blend.NameInput("A");
    blend.NameInput("B");
    REQUIRE(blend.built && blend.Build());
    Frame::Pose& mixed = blend.Run(1, 0.5f);
    mixed.inputCount = 2;
    mixed.topInput = 1;
    mixed.topInputWeight = 0.4f;
    CHECK(blend.Update() && blend.Says(blend.node, "50%"));
}

TEST(EditorAnimation_GraphLiveStates) {
    MachineScene scene;
    REQUIRE(scene.built);
    scene.Stay(1, 0.04);
    scene.Weigh(0, 0.75f);
    CHECK(scene.Update());
    // 막 들어온 상태는 비율이 없어도 지금 상태다.
    CHECK(scene.Shows(scene.walk, LiveKind::Running, 0.0f) &&
          scene.Says(scene.walk, "0%\nActive for 0.0s"));
    CHECK(scene.Shows(scene.idle, LiveKind::Running, 0.75f) && scene.Says(scene.idle, "75%"));
    CHECK(scene.Shows(scene.jump, LiveKind::None) && scene.Shows(scene.junction, LiveKind::None) &&
          scene.Says(scene.jump, {}));

    scene.Stay(1, 1.24);
    scene.frame.states.Clear();
    scene.Weigh(1, 0.6f);
    CHECK(scene.Update());
    CHECK(scene.Shows(scene.walk, LiveKind::Running, 0.6f) &&
          scene.Says(scene.walk, "60%\nActive for 1.2s") &&
          scene.Shows(scene.idle, LiveKind::None));

    // 분기점에 머물면 비율이 없다.
    scene.Stay(3, 2.0);
    scene.frame.states.Clear();
    CHECK(scene.Update());
    CHECK(scene.Shows(scene.junction, LiveKind::Running, 1.0f) &&
          scene.Says(scene.junction, "Active for 2.0s") && scene.Shows(scene.walk, LiveKind::None));

    // 상태 기계가 돌지 않으면 그 안의 상태도 돌지 않는다. 전이는 말하지 않는다.
    scene.frame.machines.Clear();
    scene.frame.poses[1] = {};
    CHECK(scene.Update());
    CHECK(scene.Shows(scene.machine, LiveKind::Idle) && scene.Shows(scene.walk, LiveKind::Idle) &&
          scene.Shows(scene.junction, LiveKind::Idle) && scene.Shows(scene.toWalk, LiveKind::None));
}

TEST(EditorAnimation_GraphLiveTransitions) {
    MachineScene scene;
    REQUIRE(scene.built);
    scene.Stay(1, 0.25);
    CHECK(scene.frame.transitions.TryPushBack(
        {.machine = 0, .transition = 0, .level = 1.0f, .progress = Optional<float>(0.3f)}));
    CHECK(scene.Update());
    CHECK(scene.Shows(scene.toWalk, LiveKind::Running, 1.0f) &&
          scene.values.Activity(scene.toWalk).progress == Optional<float>(0.3f) &&
          scene.Says(scene.toWalk, {}));
    CHECK(scene.Shows(scene.toJump, LiveKind::None) && scene.Shows(scene.disabled, LiveKind::None));

    scene.frame.transitions[0] = {
        .machine = 0, .transition = 1, .level = 0.5f, .progress = Optional<float>()};
    CHECK(scene.Update());
    CHECK(scene.Shows(scene.toWalk, LiveKind::None) &&
          scene.Shows(scene.toJump, LiveKind::Running, 0.5f) &&
          !scene.values.Activity(scene.toJump).progress);
    // 표보다 큰 번호는 다른 판의 것이다.
    scene.frame.transitions[0].transition = 7;
    scene.frame.machines[0].state = 9;
    CHECK(scene.Update() && scene.Shows(scene.toJump, LiveKind::None));
}

} // namespace animation_graph_live_values_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
