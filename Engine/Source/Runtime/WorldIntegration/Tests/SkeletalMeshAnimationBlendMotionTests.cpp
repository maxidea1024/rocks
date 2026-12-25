#include "AnimationBlendComponentRig.h"

#include <Animation/RootMotionMode.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 애니메이션 블렌드의 root motion, 보이지 않을 때의 진행, leader pose
// 시험이다(Docs/Design/AnimationBlend 6.6, 8.2절).
namespace rocks::test {
namespace skeletal_mesh_animation_blend_motion_tests_file {

using namespace blend_component_fixture;
using Phase = ClipEventPhase;

struct ModeCase {
    RootMotionMode mode;
    bool movesActor;
    bool locksRoot;
};

constexpr ModeCase ModeCases[] = {{RootMotionMode::None, false, false},
                                  {RootMotionMode::Discard, false, true},
                                  {RootMotionMode::Everything, true, true},
                                  {RootMotionMode::AnimationCompositionsOnly, false, true}};

// 방식마다 Actor가 움직이는지, root를 고정하는지다. 반복의 끝에서도 움직임이 이어진다.
TEST(SkeletalMeshBlendMotion_Modes) {
    for (const ModeCase& entry : ModeCases) {
        for (const float input : {0.0f, 0.5f, 1.0f}) {
            BlendRig rig;
            REQUIRE(rig.ready);
            const MutableBlend blend = rig.NewBlend();
            REQUIRE(blend && BlendRig::MakeRootMove(blend) && rig.SetMode(entry.mode) &&
                    rig.PlayBlend(blend, input));
            REQUIRE(rig.Tick(0.5));
            const float speed = RootSpeedAt(input);
            CHECK(rig.IsActorAt(entry.movesActor ? speed * 0.5f : 0.0f));
            CHECK(rig.IsPose(entry.locksRoot ? 0.0f : speed * 0.5f, ArmAt(input)));
            for (uint32 step = 0; step < 4; ++step) {
                REQUIRE(rig.Tick(0.5));
            }

            CHECK(rig.IsActorAt(entry.movesActor ? speed * 2.5f : 0.0f));
        }
    }
}

// 이동이 한 프레임에 여러 번 진행해도 거리와 이벤트를 잃지 않는다. 그 사이의 SetPosition은 이미
// 지난 구간의 이벤트를 바꾸지 않는다.
TEST(SkeletalMeshBlendMotion_AdvancedByMover) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && BlendRig::MakeRootMove(blend) && rig.AddClipEvent(blend, 0, "left", 0.125f) &&
            rig.AddClipEvent(blend, 0, "right", 0.375f) &&
            rig.AddClipEvent(blend, 0, "late", 0.625f) && rig.SetMode(RootMotionMode::Everything) &&
            rig.PlayBlend(blend, 0.0f));
    CHECK(Near(rig.Advance(0.25), RootSpeed * 0.25f, BlendTolerance));
    CHECK(rig.recorder.seen.IsEmpty());
    CHECK(Near(rig.Advance(0.25), RootSpeed * 0.25f, BlendTolerance));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 &&
          rig.CountOf(Phase::Triggered, "right") == 0);
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetPosition(0.75f, false).IsOk();
    }) && rig.Tick(0.5));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 &&
          rig.CountOf(Phase::Triggered, "right") == 1 &&
          rig.CountOf(Phase::Triggered, "late") == 0);
    CHECK(rig.IsAtPosition(0.75f) && rig.IsActorAt(0.0f));
}

// 이동이 진행한 뒤 Tick 전에 같은 블렌드를 다시 재생해도 지나온 구간의 이벤트가 나온다.
TEST(SkeletalMeshBlendMotion_ReplayedAfterMover) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    const auto reference = rig.Reference(BlendAsset);
    REQUIRE(blend && BlendRig::MakeRootMove(blend) && rig.AddClipEvent(blend, 0, "left", 0.125f) &&
            rig.AddClipEvent(blend, 0, "trail", 0.2f, 0.5f) &&
            rig.SetMode(RootMotionMode::Everything) && rig.PlayBlend(blend, 0.0f));
    CHECK(Near(rig.Advance(0.25), RootSpeed * 0.25f, BlendTolerance));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(reference, true).IsOk() &&
               c.SetAnimationBlendInput(Vec2(1.0f, 0.0f)).IsOk();
    }) && rig.Tick(0.25));
    CHECK(rig.CountOf(Phase::Triggered, "left") == 1 && rig.CountOf(Phase::Began, "trail") == 1 &&
          rig.CountOf(Phase::Ended, "trail") == 0);
    // 다시 시작한 재생의 시간은 다음 Tick부터 흐른다.
    CHECK(rig.IsAtPosition(0.0f) && rig.IsPose(0.0f, FastArm));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsAtPosition(0.25f / FastLength) && rig.CountOf(Phase::Ended, "trail") == 1);
}

// 컴포지션이 덮은 만큼 블렌드의 움직임이 준다.
TEST(SkeletalMeshBlendMotion_CoveredByComposition) {
    BlendRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewBlend();
    REQUIRE(blend && BlendRig::MakeRootMove(blend) && rig.SetMode(RootMotionMode::Everything) &&
            rig.PlayBlend(blend, 0.0f) &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 0.0f, SlowArm)) &&
            !rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    const float moved = RootSpeed * static_cast<float>(HalfBlend) * 0.5f;
    CHECK(rig.IsActorAt(moved));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsActorAt(moved));
}

struct HiddenCase {
    VisibilityBasedPoseTick option;
    bool advances;
    bool evaluates;
};

constexpr HiddenCase HiddenCases[] = {
    {VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones, true, true},
    {VisibilityBasedPoseTick::AlwaysTickPose, true, false},
    {VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying, false,
     false},
    {VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered, false, false},
    {VisibilityBasedPoseTick::OnlyTickPoseWhenRendered, false, false}};

// 전용 서버에서는 보이지 않으므로 설정에 따라 진행과 평가를 나눈다. 서버에서 내지 않는 이벤트는
// 나오지 않는다.
TEST(SkeletalMeshBlendMotion_Hidden) {
    for (const HiddenCase& entry : HiddenCases) {
        BlendRig rig;
        REQUIRE(rig.ready);
        const MutableBlend blend = rig.NewBlend();
        REQUIRE(blend && rig.AddClipEvent(blend, 1, "hit", 0.25f) &&
                rig.AddClipEvent(blend, 1, "sound", 0.25f));
        BlendRig::ClipOf(blend, 1).events[1].triggerOnDedicatedServer = false;
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(rig.PlayBlend(blend, 0.0f) && rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(entry.option);
            return true;
        }));
        REQUIRE(rig.SetInput(1.0f) && rig.Tick(0.5));
        CHECK(rig.IsAtPosition(entry.advances ? 0.25f : 0.0f));
        CHECK(rig.IsPose(0.0f, entry.evaluates ? FastArm : SlowArm));
        CHECK(rig.CountOf(Phase::Triggered, "hit") == (entry.advances ? 1u : 0u) &&
              rig.CountOf(Phase::Triggered, "sound") == 0);
    }
}

struct HiddenPlayingCase {
    VisibilityBasedPoseTick option;
    bool advances;
    bool endsEvents;
};

constexpr HiddenPlayingCase HiddenPlayingCases[] = {
    {VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones, true, false},
    {VisibilityBasedPoseTick::AlwaysTickPose, true, false},
    {VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying, true, false},
    {VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered, false, true},
    {VisibilityBasedPoseTick::OnlyTickPoseWhenRendered, false, false}};

// 보이지 않는 동안 컴포지션을 재생하면 설정에 따라 블렌드가 함께 진행하거나 멈춘다. 컴포지션만
// 진행하는 설정은 블렌드의 진행 중인 구간 이벤트를 끝낸다.
TEST(SkeletalMeshBlendMotion_HiddenUnderComposition) {
    for (const HiddenPlayingCase& entry : HiddenPlayingCases) {
        BlendRig rig;
        REQUIRE(rig.ready);
        const MutableBlend blend = rig.NewBlend();
        REQUIRE(blend && rig.AddClipEvent(blend, 0, "trail", 0.25f, 0.5f) &&
                rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 0.0f, FastArm)));
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(rig.PlayBlend(blend, 0.0f) && rig.Tick(0.5));
        CHECK(rig.CountOf(Phase::Began, "trail") == 1);
        REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(entry.option);
            return true;
        }) && !rig.Play(Attack).IsNull() &&
                rig.Tick(HalfBlend));
        CHECK(rig.IsAtPosition(entry.advances ? 0.5f + static_cast<float>(HalfBlend) : 0.5f));
        CHECK(rig.CountOf(Phase::Ended, "trail") == (entry.endsEvents ? 1u : 0u));
    }
}

// leader를 따르는 동안에는 leader의 pose이고 시간이 흐르지 않는다. 풀면 이어 간다.
TEST(SkeletalMeshBlendMotion_LeaderPose) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewBlend(), 1.0f) && rig.Tick(0.0));
    const ObjectHandle leader = rig.component;
    const ObjectHandle follower = rig.fixture.AddMesh();
    rig.component = follower;
    REQUIRE(!follower.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.PlayBlend(rig.NewBlend(), 0.0f) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsAtPosition(0.25f));
    const auto follow = [&](ObjectHandle target) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(follow(leader) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, FastArm) && rig.IsAtPosition(0.25f));
    REQUIRE(follow({}) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsAtPosition(0.5f));
}

} // namespace skeletal_mesh_animation_blend_motion_tests_file
} // namespace rocks::test
