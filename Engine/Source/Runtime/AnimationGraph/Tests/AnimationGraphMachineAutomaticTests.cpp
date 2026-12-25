#include "AnimationGraphMachineTestScene.h"

// 자동 전이와 상태의 남은 시간이다(Docs/Design/AnimationGraph 6.3절, 16.8절).
namespace animation_graph_machine_automatic_tests {

using namespace animation_graph_play_test;

TransitionOptions Blending(float seconds) noexcept {
    TransitionOptions options;
    options.seconds = seconds;
    return options;
}

// A(1초 클립)가 끝날 때 B(x = 0)로 가는 기계다.
struct AutomaticScene : MachineScene {
    explicit AutomaticScene(const TransitionOptions& options, bool loop = true) noexcept {
        rate = Float("Rate", 1.0f);
        a = Slider("A", {}, loop);
        b = Hold("B", 0.0f);
        (void)machine.GoAtEnd(a, b, options);
    }

    // A의 배율을 rate로 준다.
    bool StartAutomatic() noexcept {
        (void)t.Pose(AnimationOutputNodeKey, {1});
        const uint32 inputs[] = {2, 3};
        (void)machine.Add(a, inputs);
        (void)PlayClip(0, rate, t.Constant(0.0f), stateClips[0].options);
        (void)PlayClip(1);
        return Start();
    }

    AnimationValueRef rate;
    uint32 a = 0;
    uint32 b = 0;
};

// 섞기가 재생과 함께 끝나게 남은 시간이 섞는 시간일 때 시작한다.
TEST(AnimationGraphAutomatic_BlendEndsWithTheClip) {
    AutomaticScene scene(Blending(0.25f), false);
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(0.5);
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("A"));
    // A는 0.875초에 있고 반쯤 섞였다.
    CHECK(Near(scene.Step(0.125), 3.5f, PlayTolerance) && scene.IsIn("B"));
    CHECK(Near(scene.Weight("B"), 0.5f, PlayTolerance));
    CHECK(scene.Step(0.125) == 0.0f && scene.Weight("B") == 1.0f);
}

// 늦게 알아챈 만큼 짧게 섞는다.
TEST(AnimationGraphAutomatic_LateStartsBlendFaster) {
    AutomaticScene scene(Blending(0.25f), false);
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(0.875);
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("B") && Near(scene.Weight("B"), 0.5f, PlayTolerance));
    (void)scene.Step(0.0625);
    CHECK(scene.Weight("B") == 1.0f);
}

TEST(AnimationGraphAutomatic_FinishedClipChangesAtOnce) {
    AutomaticScene scene(Blending(0.25f), false);
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(2.0);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("B") && scene.Weight("B") == 1.0f);
}

// 긴 프레임이 반복 재생의 끝을 넘어도 놓치지 않는다.
TEST(AnimationGraphAutomatic_LoopingPastTheEnd) {
    AutomaticScene scene(Blending(0.25f));
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(0.5);
    // 0.25초로 돌아왔다. 남은 시간만 보면 0.75초다.
    CHECK(Near(scene.Step(0.75), 2.0f, PlayTolerance) && scene.IsIn("A"));
    (void)scene.Step(0.0625);
    CHECK(scene.IsIn("B") && scene.Weight("B") == 1.0f);
}

TEST(AnimationGraphAutomatic_TriggerTime) {
    TransitionOptions options = Blending(0.25f);
    options.triggerTime = 0.5f;
    AutomaticScene scene(options);
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(0.25);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("B") && Near(scene.Weight("B"), 0.5f, PlayTolerance));
}

// 역재생은 처음까지, 빠른 재생은 빨라진 만큼의 시간이다.
TEST(AnimationGraphAutomatic_UsesTheEffectiveSpeed) {
    AutomaticScene reverse(Blending(0.25f));
    REQUIRE(reverse.StartAutomatic());
    reverse.Set(reverse.rate, -1.0f);
    CHECK(Near(reverse.Step(0.5), 4.0f, PlayTolerance));
    (void)reverse.Step(0.25);
    CHECK(reverse.IsIn("A"));
    (void)reverse.Step(0.0625);
    CHECK(reverse.IsIn("B"));

    // 배율 2에 클립의 배율 2라 1초 클립이 0.25초에 끝난다.
    AutomaticScene fast(Blending(0.125f));
    fast.clips.Clip(0).rateScale = 2.0f;
    REQUIRE(fast.StartAutomatic());
    fast.Set(fast.rate, 2.0f);
    CHECK(Near(fast.Step(0.0625), 2.0f, PlayTolerance));
    (void)fast.Step(0.0625);
    CHECK(fast.IsIn("A"));
    (void)fast.Step(0.0625);
    CHECK(fast.IsIn("B") && Near(fast.Weight("B"), 0.5f, PlayTolerance));

    // 멈춘 재생은 끝나지 않는다.
    AutomaticScene still(Blending(0.25f));
    REQUIRE(still.StartAutomatic());
    still.Set(still.rate, 0.0f);
    (void)still.Step(4.0);
    (void)still.Step(4.0);
    CHECK(still.IsIn("A"));
}

// 다시 들어간 상태의 지난번 끝을 보고 바로 나가지 않는다.
TEST(AnimationGraphAutomatic_ReenteredStateStartsOver) {
    AutomaticScene scene(Blending(0.0f), false);
    const AnimationValueRef back = scene.Switch("Back");
    (void)scene.machine.Go(scene.b, scene.a, back, Blending(0.0f));
    REQUIRE(scene.StartAutomatic());
    (void)scene.Step(1.0);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("B"));
    scene.On(back);
    CHECK(Near(scene.Step(0.5), 4.0f, PlayTolerance) && scene.IsIn("A"));
    CHECK(scene.ChangeCount() == 1);
    scene.Off(back);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.25);
    (void)scene.Step(0.25);
    CHECK(scene.IsIn("B"));
}

// 분기점으로 가는 자동 전이는 끝까지 기다린다.
TEST(AnimationGraphAutomatic_JunctionsWaitForTheEnd) {
    MachineScene scene;
    const uint32 a = scene.Slider("A", {}, false);
    const uint32 b = scene.Hold("B", 0.0f);
    const uint32 junction = scene.machine.Junction("Junction", scene.always);
    (void)scene.machine.GoAtEnd(a, junction, Blending(0.5f));
    (void)scene.machine.Go(junction, b, scene.always, Blending(0.25f));
    REQUIRE(scene.StartMachine());
    (void)scene.Step(0.75);
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("A"));
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("A"));
    // 섞는 시간은 마지막 전이의 것이다.
    (void)scene.Step(0.125);
    CHECK(scene.IsIn("B") && Near(scene.Weight("B"), 0.5f, PlayTolerance));
}

// --- 어느 재생을 보는가 ---

// 상태 A가 fill이 만든 pose를 재생하는 기계다. A의 pose는 번호 2이고 B의 pose는 fill 뒤에 온다.
template <typename Fill>
bool LeavesWithin(double seconds, Fill fill) noexcept {
    MachineScene scene;
    // 클립 0은 1초, 클립 1은 2초다.
    if (!Must(scene.AddSlide(0.0f, 8.0f) && scene.clips.AddStill(1, 2) &&
              scene.clips.AddSample(0) && scene.clips.AddSample(0))) {
        return false;
    }

    const uint32 a = scene.machine.State("A");
    const uint32 b = scene.machine.State("B");
    (void)scene.machine.GoAtEnd(a, b, Blending(0.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {2, 2};
    (void)scene.machine.Add(a, inputs);
    const uint32 stateInput = scene.t.tables.poses.Last().poses.first + 1;
    fill(scene);
    scene.t.tables.poseInputs[stateInput] = static_cast<uint32>(scene.t.tables.poses.Size());
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    if (!Must(scene.Start())) {
        return false;
    }

    constexpr double Frame = 0.125;
    for (double time = 0.0; time < seconds + Frame; time += Frame) {
        (void)scene.Step(Frame);
    }

    return scene.IsIn("B");
}

uint32 PlayIgnored(PlayScene& scene, uint32 clip) noexcept {
    const uint32 node = scene.PlayClip(clip);
    scene.Properties<AnimationClipNodeProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("clip", ClipGuid(clip)) &&
               writer.WriteBool("ignoreForAutomatic", true);
    });
    return node;
}

TEST(AnimationGraphAutomatic_HeaviestPlaybackDecides) {
    // 가중이 더 큰 2초 클립을 본다.
    const auto heavy = [](MachineScene& scene) noexcept {
        (void)scene.Blend(3, 4, scene.t.Constant(0.75f));
        (void)scene.PlayClip(0);
        (void)scene.PlayClip(1);
    };
    CHECK(!LeavesWithin(1.5, heavy) && LeavesWithin(2.0, heavy));
    // 그 재생이 빠지면 나머지를 본다.
    const auto ignored = [](MachineScene& scene) noexcept {
        (void)scene.Blend(3, 4, scene.t.Constant(0.75f));
        (void)scene.PlayClip(0);
        (void)PlayIgnored(scene, 1);
    };
    CHECK(!LeavesWithin(0.875, ignored) && LeavesWithin(1.0, ignored));
    // 볼 재생이 없으면 끝나지 않는다.
    CHECK(!LeavesWithin(4.0, [](MachineScene& scene) noexcept { (void)PlayIgnored(scene, 0); }));
    CHECK(!LeavesWithin(4.0, [](MachineScene& scene) noexcept {
        (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    }));
}

// 블렌드를 x에서 rate로 재생한다.
void PlayBlendAt(MachineScene& scene, float x, float rate) noexcept {
    const AnimationValueRef zero = scene.t.Constant(0.0f);
    (void)scene.t.Pose(AnimationBlendNodeKey, {},
                       {scene.t.Constant(x), zero, scene.t.Constant(rate), zero});
    scene.Properties<AnimationBlendNodeProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("blend", BlendGuid).IsOk();
    });
}

TEST(AnimationGraphAutomatic_BlendPlayback) {
    const auto blend = [](MachineScene& scene) noexcept { PlayBlendAt(scene, 0.0f, 1.0f); };
    CHECK(!LeavesWithin(0.875, blend) && LeavesWithin(1.0, blend));
    // 1초와 2초 표본을 반씩 섞으면 1초에 0.75를 가므로 4/3초에 끝난다.
    const auto mixed = [](MachineScene& scene) noexcept {
        scene.clips.data.samples[1].clip = 1;
        PlayBlendAt(scene, 0.5f, 1.0f);
    };
    CHECK(!LeavesWithin(1.25, mixed) && LeavesWithin(1.375, mixed));
    CHECK(!LeavesWithin(4.0, [](MachineScene& scene) noexcept { PlayBlendAt(scene, 0.0f, 0.0f); }));
}

// 길이가 0이면 이미 끝에 있다. 들어간 다음 갱신에서 떠난다.
TEST(AnimationGraphAutomatic_NoLength) {
    const auto clip = [](MachineScene& scene) noexcept {
        scene.clips.Clip(0).playLength = 0.0f;
        (void)scene.PlayClip(0);
    };
    CHECK(!LeavesWithin(0.0, clip) && LeavesWithin(0.125, clip));
    const auto blend = [](MachineScene& scene) noexcept {
        scene.clips.Clip(0).playLength = 0.0f;
        PlayBlendAt(scene, 0.0f, 1.0f);
    };
    CHECK(!LeavesWithin(0.0, blend) && LeavesWithin(0.125, blend));
}

// 상태 안의 상태 기계가 재생하는 것도 센다.
TEST(AnimationGraphAutomatic_NestedMachine) {
    const auto nested = [](MachineScene& scene) noexcept {
        MachineBuilder inner(scene.t);
        const uint32 state = inner.State("Inside");
        MachineOptions options;
        options.name = "Inner";
        const uint32 inputs[] = {3};
        (void)inner.Add(state, inputs, options);
        (void)scene.PlayClip(0);
    };
    CHECK(!LeavesWithin(0.875, nested) && LeavesWithin(1.0, nested));
}

// 저장한 pose의 재생은 읽는 노드가 모두 상태 안에 있을 때만 센다.
TEST(AnimationGraphAutomatic_SavedPoses) {
    const auto inside = [](MachineScene& scene) noexcept {
        (void)scene.Blend(3, 4, scene.t.Constant(0.5f));
        (void)scene.UsePose(5);
        (void)scene.UsePose(5);
        (void)scene.SavePose(6);
        (void)scene.PlayClip(0);
    };
    CHECK(!LeavesWithin(0.875, inside) && LeavesWithin(1.0, inside));

    MachineScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 a = scene.machine.State("A");
    const uint32 b = scene.machine.State("B");
    (void)scene.machine.GoAtEnd(a, b, Blending(0.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {2, 3};
    (void)scene.machine.Add(a, inputs);
    (void)scene.UsePose(4);
    (void)scene.UsePose(4);
    (void)scene.SavePose(5);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    for (uint32 update = 0; update < 20; ++update) {
        (void)scene.Step(0.125);
    }

    CHECK(scene.IsIn("A"));
}

} // namespace animation_graph_machine_automatic_tests
