#include "AnimationGraphComponentRig.h"

#include <Animation/RootMotionMode.generated.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프의 root motion과 보이지 않을 때의 진행이다(Docs/Design/AnimationGraph
// 15.6, 15.9절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_motion_tests_file {

using namespace graph_component_fixture;
using Mode = RootMotionMode;
using Option = VisibilityBasedPoseTick;

// 컴포지션의 root가 +X로 움직이는 속도(cm/s)와 arm 이동이다.
constexpr float PlayedSpeed = 128.0f;
constexpr float PlayedArm = 60.0f;
constexpr double Half = 0.5;

struct MotionRig : GraphRig {
    // 2초 동안 root가 PlayedSpeed로 움직이는 컴포지션이다.
    MutableComposition Moving(StringView group = "DefaultGroup",
                              StringView slot = "DefaultSlot") noexcept {
        MutableComposition made = Pose(group, slot, 0.0f, PlayedArm);
        if (!made) {
            return {};
        }

        AnimationClipData& data = EditClip(made->clips[0]);
        data.playback.sampleRate =
            FrameRate::TryCreate(1, static_cast<uint32>(CompositionLength)).Value();
        data.playback.sampleCount = 2;
        data.rootMotion.enable = true;
        made->hasRootMotion = true;
        return data.playback.tracks[Root].translation.TryPushBack(
                   Vec3(PlayedSpeed * CompositionLength, 0.0f, 0.0f))
                   ? Move(made)
                   : MutableComposition{};
    }

    bool UseMoving(Mode mode) noexcept {
        GraphSpec spec;
        spec.moves = true;
        return ready && SetMode(mode) && UseGraph(spec);
    }

    bool Hide(Option option) noexcept {
        fixture.world->SetDedicatedServer(true);
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(option);
            return true;
        });
    }
};

struct ModeCase {
    Mode mode;
    bool movesActor;
    bool locksRoot;
};

constexpr ModeCase ModeCases[] = {{Mode::None, false, false},
                                  {Mode::Discard, false, true},
                                  {Mode::Everything, true, true},
                                  {Mode::AnimationCompositionsOnly, false, false}};

// 방식마다 Actor가 움직이는지, root를 고정하는지다. 반복의 끝에서도 이어진다.
TEST(SkeletalMeshGraphMotion_Modes) {
    for (const ModeCase& entry : ModeCases) {
        MotionRig rig;
        REQUIRE(rig.UseMoving(entry.mode));
        CHECK(rig.IsArm(CalmArm) && rig.IsActorAt(0.0f));
        REQUIRE(rig.Tick(Half));
        CHECK(rig.IsActorAt(entry.movesActor ? GraphRootSpeed * 0.5f : 0.0f));
        CHECK(rig.IsPose(entry.locksRoot ? 0.0f : GraphRootSpeed * 0.5f, CalmArm));
        for (uint32 step = 0; step < 4; ++step) {
            REQUIRE(rig.Tick(Half));
        }

        CHECK(rig.IsActorAt(entry.movesActor ? GraphRootSpeed * 2.5f : 0.0f));
    }
}

// 자세의 속성으로 움직이는 메시는 그래프의 root를 고정한다. 그래프의 움직임을 Actor에 쓰지는
// 않는다(Docs/Design/MotionWarping 4.6절).
TEST(SkeletalMeshGraphMotion_AttributeLocksRoot) {
    for (const Mode mode : {Mode::None, Mode::AnimationCompositionsOnly}) {
        MotionRig rig;
        REQUIRE(rig.UseMoving(mode) && rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetAttributeRootMotion(AttributeRootMotion::Velocity);
            return true;
        }));
        REQUIRE(rig.Tick(Half));
        CHECK(rig.IsActorAt(0.0f));
        CHECK(rig.IsPose(mode == Mode::None ? GraphRootSpeed * 0.5f : 0.0f, CalmArm));
    }
}

// Everything은 슬롯이 덮은 만큼 컴포지션, 남은 만큼 그래프의 움직임이다.
TEST(SkeletalMeshGraphMotion_SlotAndGraph) {
    MotionRig rig;
    REQUIRE(rig.UseMoving(Mode::Everything) && rig.Apply(Attack, rig.Moving()) &&
            !rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    // 블렌드 인의 절반이다.
    float expected = (GraphRootSpeed + PlayedSpeed) * 0.5f * static_cast<float>(HalfBlend);
    CHECK(rig.IsActorAt(expected) && rig.IsPose(0.0f, (CalmArm + PlayedArm) * 0.5f));
    REQUIRE(rig.Tick(Half));
    expected += PlayedSpeed * 0.5f;
    CHECK(rig.IsActorAt(expected) && rig.IsPose(0.0f, PlayedArm));
}

// 트랙이 둘이어도 첫 트랙의 슬롯에서 한 번만 움직인다. 첫 트랙의 슬롯이 그래프에 없으면
// Everything은 움직이지 않는다.
TEST(SkeletalMeshGraphMotion_TwoTracks) {
    for (const bool showsFirst : {true, false}) {
        MotionRig rig;
        REQUIRE(rig.UseMoving(Mode::Everything));
        const MutableComposition data =
            rig.Moving("DefaultGroup", showsFirst ? "DefaultSlot" : "UpperBody");
        REQUIRE(data);
        AnimationCompositionTrack second(rig.fixture.allocator);
        second.slot = rig.N(showsFirst ? "UpperBody" : "DefaultSlot");
        second.length = CompositionLength;
        REQUIRE(second.segments.TryPushBack(data->tracks[0].segments[0]) &&
                data->tracks.TryPushBack(Move(second)));
        // 블렌드 없이 바로 덮는다.
        data->blendIn.time = 0.0f;
        REQUIRE(rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() && rig.Tick(Half));
        CHECK(rig.IsPose(0.0f, PlayedArm));
        CHECK(rig.IsActorAt(showsFirst ? PlayedSpeed * 0.5f : 0.0f));
    }
}

// 그래프에 없는 슬롯은 Everything에서 움직이지 않는다. AnimationCompositionsOnly는 그래프를 보지
// 않는다.
TEST(SkeletalMeshGraphMotion_MissingSlot) {
    for (const Mode mode : {Mode::Everything, Mode::AnimationCompositionsOnly}) {
        MotionRig rig;
        REQUIRE(rig.UseMoving(mode) && rig.Apply(Attack, rig.Moving("Face", "Mouth")) &&
                !rig.Play(Attack).IsNull() && rig.Tick(Half));
        const bool isEverything = mode == Mode::Everything;
        CHECK(rig.IsActorAt((isEverything ? GraphRootSpeed : PlayedSpeed) * 0.5f));
        CHECK(rig.IsPose(isEverything ? 0.0f : GraphRootSpeed * 0.5f, CalmArm));
    }
}

// 보이지 않아 컴포지션만 진행한 프레임에도 마지막 갱신의 비율로 움직인다.
TEST(SkeletalMeshGraphMotion_HiddenCompositionOnly) {
    MotionRig rig;
    REQUIRE(rig.UseMoving(Mode::Everything) && rig.Apply(Attack, rig.Moving()) &&
            !rig.Play(Attack).IsNull() && rig.Tick(Half));
    CHECK(rig.IsActorAt(PlayedSpeed * 0.5f));
    REQUIRE(rig.Hide(Option::OnlyTickAnimationCompositionsWhenNotRendered) && rig.Tick(0.25));
    CHECK(rig.IsActorAt(PlayedSpeed * 0.75f));
}

// 숨은 뒤에 시작한 컴포지션도 움직인다. 앞의 갱신에는 그 슬롯에 도는 재생이 없었다.
TEST(SkeletalMeshGraphMotion_HiddenBeforePlay) {
    MotionRig rig;
    REQUIRE(rig.UseMoving(Mode::Everything) && rig.Apply(Attack, rig.Moving()) &&
            rig.Hide(Option::OnlyTickAnimationCompositionsWhenNotRendered) && rig.Tick(0.25));
    CHECK(rig.IsActorAt(0.0f));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(Half));
    CHECK(rig.IsActorAt(PlayedSpeed * 0.5f));
}

// 이동이 먼저 진행하면 움직임을 가져가고, 그 프레임의 Tick은 pose만 구한다.
TEST(SkeletalMeshGraphMotion_AdvancedByMover) {
    MotionRig rig;
    REQUIRE(rig.UseMoving(Mode::Everything) && rig.Set("Speed", 0.0f));
    CHECK(Near(rig.Advance(0.25), GraphRootSpeed * 0.25f, BlendTolerance));
    CHECK(Near(rig.Advance(0.125), GraphRootSpeed * 0.125f, BlendTolerance));
    REQUIRE(rig.Tick(Half));
    CHECK(rig.IsActorAt(0.0f) && rig.IsArm(CalmArm));
}

// 그래프를 로드하기 전이거나 시작하지 못했으면 slotLayers의 비율로 움직인다.
TEST(SkeletalMeshGraphMotion_WithoutInstance) {
    for (const bool fails : {false, true}) {
        MotionRig rig;
        GraphSpec foreign;
        foreign.skeleton = ForeignSkeleton;
        REQUIRE(rig.ready && rig.SetMode(Mode::Everything) && rig.SetGraph());
        REQUIRE(!fails || rig.ApplyGraphError(rig.NewGraph(foreign)) == ErrorCode::None);
        REQUIRE(rig.Apply(Attack, rig.Moving()) && !rig.Play(Attack).IsNull() && rig.Tick(Half));
        CHECK(!rig.IsGraphPlaying() && rig.IsActorAt(PlayedSpeed * 0.5f) && rig.IsArm(PlayedArm));
    }
}

struct HiddenCase {
    Option option;
    // 컴포지션이 없을 때 그래프를 갱신하고 평가하는지다.
    bool updatesIdle;
    bool evaluatesIdle;
    // 컴포지션을 재생하는 동안이다.
    bool updatesPlaying;
    bool evaluatesPlaying;
    bool endsEvents;
};

constexpr HiddenCase HiddenCases[] = {
    {Option::AlwaysTickPoseAndRefreshBones, true, true, true, true, false},
    {Option::AlwaysTickPose, true, false, true, false, false},
    {Option::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying, false, false, true, true,
     false},
    {Option::OnlyTickAnimationCompositionsWhenNotRendered, false, false, false, false, true},
    {Option::OnlyTickPoseWhenRendered, false, false, false, false, false}};

// 보이지 않을 때 설정마다 갱신하는지, 평가하는지, 진행 중인 구간을 끝내는지다.
TEST(SkeletalMeshGraphHidden_Options) {
    GraphSpec eventful;
    eventful.withEvents = true;
    for (const HiddenCase& entry : HiddenCases) {
        MotionRig idle;
        REQUIRE(idle.ready && idle.UseGraph(eventful) && idle.Hide(entry.option));
        // 두 클립이 반씩 섞이면 앞 클립의 이벤트도 나온다.
        REQUIRE(idle.Set("Speed", 0.5f) && idle.Tick(0.3125));
        CHECK(idle.CountOf(Phase::Triggered, "step") == (entry.updatesIdle ? 1u : 0u));
        CHECK(idle.IsArm(entry.evaluatesIdle ? (CalmArm + FastestArm) * 0.5f : CalmArm));

        MotionRig playing;
        REQUIRE(playing.ready && playing.UseGraph(eventful) && playing.Tick(0.625));
        CHECK(playing.CountOf(Phase::Began, "swing") == 1);
        REQUIRE(
            playing.Apply(Attack, playing.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm)) &&
            !playing.Play(Attack).IsNull() && playing.Hide(entry.option) && playing.Tick(0.0625));
        CHECK(playing.CountOf(Phase::Ended, "swing") == (entry.endsEvents ? 1u : 0u));
        CHECK(playing.CountOf(Phase::Ticked, "swing") == (entry.updatesPlaying ? 2u : 1u));
        // 블렌드 인의 4분의 1이다.
        CHECK(playing.IsArm(entry.evaluatesPlaying ? CalmArm + (PlayedArm - CalmArm) * 0.25f
                                                   : CalmArm));
    }
}

} // namespace skeletal_mesh_animation_graph_motion_tests_file
} // namespace rocks::test
