#include "AnimationGraphMachineTestScene.h"

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectBlend.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationSelectByBoolProperties.h>
#include <Base/InitializerList.h>

// 전이와 고르기의 본별 프로필이다(Docs/Design/AnimationGraph 17.3절). 프로필은 child만 바꾸므로
// tip은 늘 전체 비율이다.
namespace animation_graph_bone_profile_tests {

using namespace animation_graph_play_test;

constexpr float Far = 8.0f;
constexpr uint64 MaxAttempts = 4096;

struct ProfileScene : MachineScene {
    ProfileScene() noexcept {
        CHECK(AddProfile("Half", 0.5f) && AddProfile("Same", 2.0f) && AddProfile("AtOnce", 0.0f) &&
              AddProfile("Heavy", 2.0f, BoneBlendProfileMode::WeightFactor));
    }

    // child와 tip이 함께 (x, 10, 0)에 서는 1초 클립이다.
    uint32 AddBoth(float x) noexcept {
        CHECK(AddHold(x));
        const uint32 clip = LastClip();
        const Vec3 position(x, 10.0f, 0.0f);
        ClipPlaybackTrack track(Memory());
        CHECK(track.translation.TryPushBack(position) && track.translation.TryPushBack(position) &&
              track.rotation.TryPushBack(Quat::Identity()) &&
              track.rotation.TryPushBack(Quat::Identity()) && track.scale.TryPushBack(Vec3::One()));
        AnimationClipData& data = clips.Clip(clip);
        CHECK(data.playback.trackToBone.TryPushBack(Tip) &&
              data.playback.tracks.TryPushBack(Move(track)));
        return clip;
    }

    uint32 Stand(StringView name, float x) noexcept {
        const uint32 clip = AddBoth(x);
        return Play(name, clip);
    }

    // 진행한 뒤 두 본의 x가 기대와 같은지 본다.
    bool Moves(double seconds, float child, float tip) noexcept {
        (void)Step(seconds);
        return Near(X(Child), child, PlayTolerance) && Near(X(Tip), tip, PlayTolerance);
    }
};

// --- 전이 ---

TransitionOptions With(StringView profile, float seconds = 1.0f) noexcept {
    TransitionOptions options;
    options.seconds = seconds;
    options.boneProfile = profile;
    return options;
}

// A(0) → B(8) → C(0)이다.
struct ChainScene : ProfileScene {
    explicit ChainScene(const TransitionOptions& first,
                        const TransitionOptions& second = {}) noexcept {
        toB = Switch("ToB");
        toC = Switch("ToC");
        const uint32 a = Stand("A", 0.0f);
        const uint32 b = Stand("B", Far);
        const uint32 c = Stand("C", 0.0f);
        CHECK(clips.AddCurve(1, "Smile", 1.0f, 1.0f));
        (void)machine.Go(a, b, toB, first);
        (void)machine.Go(b, c, toC, second);
        started = StartMachine();
        CHECK(started && Moves(0.25, 0.0f, 0.0f));
        On(toB);
    }

    AnimationValueRef toB;
    AnimationValueRef toC;
    bool started = false;
};

// child가 두 배 빨리 끝난다. 상태의 가중과 커브와 끝나는 때는 전체 비율이다.
TEST(AnimationGraphBoneProfile_TransitionTimeFactor) {
    ChainScene scene(With("Half"));
    REQUIRE(scene.started && scene.binding->Warnings().IsEmpty());
    CHECK(scene.Moves(0.25, 4.0f, 2.0f));
    CHECK(Near(scene.Weight("B"), 0.25f, PlayTolerance));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.25f, PlayTolerance));
    CHECK(scene.Moves(0.25, Far, 4.0f));
    CHECK(scene.Moves(0.25, Far, 6.0f) && scene.Weight("A") > 0.0f);
    CHECK(scene.Moves(0.25, Far, Far) && scene.Weight("A") == 0.0f);
}

TEST(AnimationGraphBoneProfile_TransitionScales) {
    ChainScene same(With("Same"));
    REQUIRE(same.started);
    CHECK(same.Moves(0.25, 2.0f, 2.0f) && same.Moves(0.5, 6.0f, 6.0f));

    ChainScene atOnce(With("AtOnce"));
    REQUIRE(atOnce.started);
    CHECK(atOnce.Moves(0.25, Far, 2.0f));

    ChainScene heavy(With("Heavy"));
    REQUIRE(heavy.started);
    CHECK(heavy.Moves(0.25, Far * 0.5f / 0.875f, 2.0f));
    CHECK(heavy.Moves(0.25, Far * 0.8f, 4.0f));
    // 끝에서 이어진다.
    (void)heavy.Step(0.4990234375);
    CHECK(heavy.Weight("A") > 0.0f && Far - heavy.X(Child) < 0.01f);
    CHECK(heavy.Moves(0.25, Far, Far));
}

// 쌓인 전이는 저마다 제 프로필로 섞는다.
TEST(AnimationGraphBoneProfile_StackedTransitions) {
    ChainScene plain(With("Half"));
    REQUIRE(plain.started);
    CHECK(plain.Moves(0.25, 4.0f, 2.0f));
    plain.On(plain.toC);
    // 앞 전이는 child 8, tip 4까지 갔고 그 위에 C를 0.25 섞는다.
    CHECK(plain.Moves(0.25, 6.0f, 3.0f));

    ChainScene both(With("Half"), With("Half"));
    REQUIRE(both.started);
    CHECK(both.Moves(0.25, 4.0f, 2.0f));
    both.On(both.toC);
    CHECK(both.Moves(0.25, 4.0f, 3.0f));

    // 프로필은 뒤의 전이에만 있다.
    ChainScene last(With(""), With("Half"));
    REQUIRE(last.started);
    CHECK(last.Moves(0.25, 2.0f, 2.0f));
    last.On(last.toC);
    CHECK(last.Moves(0.25, 2.0f, 3.0f));
}

// 같은 이름은 전이가 여럿이어도 한 번 알리고, 있는 프로필은 그대로 쓴다.
TEST(AnimationGraphBoneProfile_TransitionMissingProfile) {
    ChainScene missing(With("Nowhere"), With("Nowhere"));
    REQUIRE(missing.started && missing.binding->Warnings().Size() == 1);
    const AnimationGraphWarning& warning = missing.binding->Warnings()[0];
    CHECK(warning.kind == AnimationGraphWarningKind::MissingBlendProfile && warning.index == 1 &&
          warning.name == missing.N("Nowhere"));
    CHECK(missing.Moves(0.25, 2.0f, 2.0f));

    ChainScene mixed(With("Half"), With("Nowhere"));
    REQUIRE(mixed.started && mixed.binding->Warnings().Size() == 1);
    CHECK(mixed.Moves(0.25, 4.0f, 2.0f));
    mixed.On(mixed.toC);
    CHECK(mixed.Moves(0.25, 6.0f, 3.0f));
}

// 관성 전이는 섞지 않고 받는 쪽에 이름을 넘긴다. 없는 이름은 넘기지 않는다.
TEST(AnimationGraphBoneProfile_TransitionInertial) {
    for (const StringView profile : {StringView("Half"), StringView("Nowhere")}) {
        TransitionOptions options = With(profile, 0.5f);
        options.mode = AnimationTransitionMode::Inertial;
        ChainScene scene(options);
        REQUIRE(scene.started);
        CHECK(scene.Moves(0.25, Far, Far));
        const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
        REQUIRE(requests.Size() == 1);
        CHECK(requests[0].seconds == 0.5f);
        const bool exists = profile == StringView("Half");
        CHECK(requests[0].boneProfile == (exists ? scene.N("Half") : Name()));
    }
}

// 전이 그래프는 프로필을 쓰지 않는다. 없는 이름도 알리지 않는다.
TEST(AnimationGraphBoneProfile_TransitionGraph) {
    for (const StringView profile : {StringView("Half"), StringView("Nowhere")}) {
        TransitionOptions options = With(profile);
        options.mode = AnimationTransitionMode::Custom;
        ProfileScene scene;
        const AnimationValueRef toB = scene.Switch("ToB");
        const uint32 a = scene.Stand("A", 0.0f);
        const uint32 b = scene.Stand("B", Far);
        const uint32 go = scene.machine.Go(a, b, toB, options);
        scene.AddStates();
        scene.Crossfade(go);
        REQUIRE(scene.Start() && scene.binding->Warnings().IsEmpty());
        CHECK(scene.Moves(0.25, 0.0f, 0.0f));
        scene.On(toB);
        CHECK(scene.Moves(0.25, 2.0f, 2.0f));
    }
}

// --- 고르기 ---

// 거짓이면 A(0), 참이면 B(8)를 1초에 걸쳐 고른다.
struct SelectScene : ProfileScene {
    explicit SelectScene(StringView profile, AnimationSelectTransition transition =
                                                 AnimationSelectTransition::Blend) noexcept {
        condition = Switch("Condition");
        const uint32 a = AddBoth(0.0f);
        const uint32 b = AddBoth(Far);
        CHECK(clips.AddCurve(b, "Smile", 1.0f, 1.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        // 입력은 참, 거짓의 순서다.
        (void)t.Pose(AnimationSelectByBoolNodeKey, {2, 3},
                     {condition, t.Constant(1.0f), t.Constant(1.0f)});
        const Array<uint8> blend =
            Record<AnimationSelectBlend>([&](NodePropertyWriter& writer) noexcept {
                return writer.WriteEnum("easing", BlendEasing::Linear) &&
                       writer.WriteEnum("transition", transition) &&
                       writer.WriteText("boneProfile", profile);
            });
        Properties<AnimationSelectByBoolProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecord("blend", GeneratedType<AnimationSelectBlend>::Schema(), blend.View())
                .IsOk();
        });
        (void)PlayClip(b);
        (void)PlayClip(a);
        started = Start();
        CHECK(started && Moves(0.25, 0.0f, 0.0f));
    }

    AnimationValueRef condition;
    bool started = false;
};

TEST(AnimationGraphBoneProfile_SelectTimeFactor) {
    SelectScene scene("Half");
    REQUIRE(scene.started && scene.binding->Warnings().IsEmpty());
    scene.On(scene.condition);
    CHECK(scene.Moves(0.25, 4.0f, 2.0f));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.25f, PlayTolerance));
    CHECK(scene.Moves(0.25, Far, 4.0f) && scene.Moves(0.25, Far, 6.0f));
    CHECK(scene.Moves(0.25, Far, Far));
    // 다 옮긴 뒤에 되돌린다.
    scene.Off(scene.condition);
    CHECK(scene.Moves(0.25, 4.0f, 6.0f) && scene.Moves(0.25, 0.0f, 4.0f));
    CHECK(scene.Moves(0.5, 0.0f, 0.0f));
}

// 도중에 되돌리면 본마다 그때의 가중에서 이어 간다.
TEST(AnimationGraphBoneProfile_SelectChangesHalfway) {
    SelectScene scene("Half");
    REQUIRE(scene.started);
    scene.On(scene.condition);
    CHECK(scene.Moves(0.25, 4.0f, 2.0f));
    // 되돌아갈 몫이 0.25라 0.25초 걸린다.
    scene.Off(scene.condition);
    CHECK(scene.Moves(0.0, 4.0f, 2.0f));
    CHECK(scene.Moves(0.0625, 2.0f, 1.5f));
    // 다시 고르면 남은 몫은 1 − 0.1875다.
    scene.On(scene.condition);
    CHECK(scene.Moves(0.0, 2.0f, 1.5f));
    CHECK(scene.Moves(0.203125, 5.0f, 1.5f + 6.5f * 0.25f));
    CHECK(scene.Moves(1.0, Far, Far));
}

TEST(AnimationGraphBoneProfile_SelectWeightFactor) {
    SelectScene scene("Heavy");
    REQUIRE(scene.started);
    scene.On(scene.condition);
    CHECK(scene.Moves(0.25, Far * 0.5f / 0.875f, 2.0f));
    scene.Off(scene.condition);
    // 전체 가중은 0.875와 0.125다. 고른 쪽에 2를 곱하고 다른 쪽을 2로 나눈다.
    CHECK(scene.Moves(0.125, Far * 0.0625f / 1.8125f, 1.0f));
    CHECK(scene.Moves(0.125, 0.0f, 0.0f));
}

// 고른 입력을 아직 갱신하지 않은 때에도 앞의 자세를 보인다.
TEST(AnimationGraphBoneProfile_SelectBeforeTimePasses) {
    for (const StringView profile : {StringView("Half"), StringView("Heavy")}) {
        SelectScene scene(profile);
        REQUIRE(scene.started);
        scene.On(scene.condition);
        CHECK(scene.Moves(0.0, 0.0f, 0.0f));
    }

    // 배율이 0인 본의 앞 자세는 가중이 0이다. 그래도 남은 입력을 보인다.
    SelectScene atOnce("AtOnce");
    REQUIRE(atOnce.started);
    atOnce.On(atOnce.condition);
    CHECK(atOnce.Moves(0.0, 0.0f, 0.0f) && atOnce.Moves(0.25, Far, 2.0f));
}

TEST(AnimationGraphBoneProfile_SelectMissingProfile) {
    SelectScene scene("Nowhere");
    REQUIRE(scene.started && scene.binding->Warnings().Size() == 1);
    CHECK(scene.binding->Warnings()[0].kind == AnimationGraphWarningKind::MissingBlendProfile);
    scene.On(scene.condition);
    CHECK(scene.Moves(0.25, 2.0f, 2.0f));
}

TEST(AnimationGraphBoneProfile_SelectInertial) {
    for (const StringView profile : {StringView("Half"), StringView("Nowhere")}) {
        SelectScene scene(profile, AnimationSelectTransition::Inertial);
        REQUIRE(scene.started);
        scene.On(scene.condition);
        CHECK(scene.Moves(0.25, Far, Far));
        const Span<const AnimationInertialRequest> requests = scene.graph->InertialRequests();
        REQUIRE(requests.Size() == 1);
        const bool exists = profile == StringView("Half");
        CHECK(requests[0].boneProfile == (exists ? scene.N("Half") : Name()));
    }
}

// --- 할당 ---

// 연결과 준비는 할당마다 실패해도 OutOfMemory다. 그 뒤의 갱신과 평가는 할당하지 않는다.
void CheckAllocations(ProfileScene& scene, AnimationValueRef condition) noexcept {
    constexpr uint32 WarmUpdates = 32;
    constexpr uint32 Updates = 64;
    constexpr uint32 SwitchEvery = 3;
    NFailAllocator failing(scene.Memory());
    bool made = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxAttempts && !made; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto binding = scene.Bind(failing);
        if (!binding) {
            CHECK(binding.Error() == ErrorCode::OutOfMemory);
            ++failures;
            continue;
        }

        AnimationGraphInstance instance(failing);
        const auto initialized = instance.Initialize(binding.Value());
        made = initialized.IsOk();
        failures += made ? 0 : 1;
        CHECK(made || initialized.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(made && failures > 0);
    failing.DisableFailure();
    AnimationGraphInstance instance(failing);
    REQUIRE(instance.Initialize(scene.binding));
    const auto runs = [&](uint32 update) noexcept {
        scene.Set(condition, Slot::FromBool(update / SwitchEvery % 2 == 0));
        return instance.SetParameters(scene.values.View()) &&
               instance.Update(scene.NextStep(0.0625)) &&
               instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    for (uint32 update = 0; update < WarmUpdates; ++update) {
        REQUIRE(runs(update));
    }

    failing.FailFromAttempt(1);
    for (uint32 update = 0; update < Updates; ++update) {
        CHECK(runs(update));
    }

    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
}

TEST(AnimationGraphBoneProfile_Allocations) {
    SelectScene select("Half");
    REQUIRE(select.started);
    CheckAllocations(select, select.condition);

    ProfileScene machine;
    const AnimationValueRef toB = machine.Switch("ToB");
    const uint32 a = machine.Stand("A", 0.0f);
    const uint32 b = machine.Stand("B", Far);
    (void)machine.machine.Go(a, b, toB, With("Half"));
    (void)machine.machine.Go(b, a, machine.always, With("Nowhere"));
    REQUIRE(machine.StartMachine());
    CheckAllocations(machine, toB);
}

} // namespace animation_graph_bone_profile_tests
