#include "PoseUpdateRig.h"
#include "RagdollTestSupport.h"
#include "RootMotionRig.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// pose를 몇 프레임에 한 번만 계산하고 그 사이를 보간하거나 그대로 두는 시험이다
// (Docs/Design/AnimationBudget 2.4, 5.1절). 움직이는 단일 클립의 arm 이동은 10 + 30 × 초다.
namespace rocks::test {
namespace skeletal_mesh_pose_update_tests_file {

using namespace pose_update_fixture;
using ragdoll_test_support::Ragdoll;
using Mode = PoseUpdateMode;
using Option = VisibilityBasedPoseTick;

// 두 기록이 이벤트의 종류, 차례, 이름까지 같은지다. 이름의 번호와 핸들은 rig마다 다르다.
template <class Left, class Right>
bool SameRecords(Left& left, Right& right, std::initializer_list<StringView> names) noexcept {
    if (left.recorder.seen.Size() != right.recorder.seen.Size()) {
        return false;
    }

    for (usize index = 0; index < left.recorder.seen.Size(); ++index) {
        Seen first = left.recorder.seen[index];
        Seen second = right.recorder.seen[index];
        for (const StringView name : names) {
            if ((first.name == left.N(name)) != (second.name == right.N(name))) {
                return false;
            }
        }

        first.name = Name{};
        second.name = Name{};
        first.handle = 0;
        second.handle = 0;
        if (!(first == second)) {
            return false;
        }
    }

    return true;
}

TEST(PoseUpdateStep_Rules) {
    static_assert(PoseUpdateStep{}.IsValid());
    CHECK(!MakeStep(Mode::EveryFrame, false).IsValid());
    CHECK(!MakeStep(Mode::EveryFrame, true, 0.5f).IsValid());
    CHECK(MakeStep(Mode::Hold, true).IsValid() && MakeStep(Mode::Hold, false).IsValid());
    CHECK(!MakeStep(Mode::Hold, false, 0.5f).IsValid());
    CHECK(MakeStep(Mode::Interpolate, false, 0.5f).IsValid());
    CHECK(MakeStep(Mode::Interpolate, true, 1.0f).IsValid());
    CHECK(!MakeStep(Mode::Interpolate, true, 0.0f).IsValid());
    CHECK(!MakeStep(Mode::Interpolate, true, 1.5f).IsValid());
    CHECK(!MakeStep(Mode::Interpolate, true, -0.5f).IsValid());
}

// 건너뛰어도 시간과 이벤트는 매 프레임 계산할 때와 비트까지 같다. pose는 계산한 Tick에만 바뀌고,
// 그때는 매 프레임 계산한 pose와 같다.
TEST(SkeletalMeshPoseUpdate_TimeKeepsRunning) {
    for (const Mode mode : {Mode::Hold, Mode::Interpolate}) {
        PoseRig plain;
        PoseRig skipping;
        for (PoseRig* rig : {&plain, &skipping}) {
            REQUIRE(rig->ready && rig->PlayMoving(true));
            const MutableComposition data = rig->Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
            REQUIRE(data && rig->AddEvent(data, "hit", 0.5f, 0.0f, false) &&
                    rig->AddEvent(data, "combo", 0.75f, 0.0f, true) &&
                    rig->AddEvent(data, "trail", 0.25f, 1.25f, false) && rig->Apply(Attack, data));
        }

        uint32 finalized = 0;
        REQUIRE(skipping.CountFinalized(finalized));
        for (uint32 tick = 0; tick < 24; ++tick) {
            if (tick == 5) {
                REQUIRE(!plain.Play(Attack).IsNull() && !skipping.Play(Attack).IsNull());
            }

            const float before = skipping.ArmX();
            REQUIRE(plain.Tick(Step) && skipping.TickWith(Step, StepOf(mode, tick)));
            CHECK(plain.ClipTime() == skipping.ClipTime());
            if (tick % Interval == 0 && mode == Mode::Hold) {
                CHECK(skipping.ArmX() == plain.ArmX());
            } else if (mode == Mode::Hold) {
                CHECK(skipping.ArmX() == before);
            }

            // 이벤트는 늦지 않고 그 Tick에 난다.
            CHECK(
                SameRecords(plain, skipping, {"A", "B", "step", "swing", "hit", "combo", "trail"}));
        }

        CHECK(plain.recorder.Has(AllEnded()));
        CHECK(mode != Mode::Hold || finalized == 24 / Interval);
    }
}

// 계산한 pose로 세 프레임에 걸쳐 옮긴다. 다음 계산 바로 앞 프레임에 닿는다.
TEST(SkeletalMeshPoseUpdate_Interpolates) {
    PoseRig rig;
    PoseRig plain;
    REQUIRE(rig.ready && rig.PlayMoving() && plain.ready && plain.PlayMoving());
    uint32 finalized = 0;
    REQUIRE(rig.CountFinalized(finalized));
    // 처음에는 이어 갈 pose가 없어 바로 그 pose가 된다. 그동안은 옮길 것이 없다.
    constexpr float First = ReferenceArm + ArmPerStep;
    for (uint32 tick = 0; tick < Interval; ++tick) {
        REQUIRE(rig.TickWith(Step, StepOf(Mode::Interpolate, tick)));
        CHECK(rig.IsArm(First));
    }

    CHECK(finalized == 1);
    // 0.5초의 pose로 옮긴다.
    constexpr float Second = ReferenceArm + 4.0f * ArmPerStep;
    for (uint32 tick = 0; tick < Interval; ++tick) {
        REQUIRE(rig.TickWith(Step, StepOf(Mode::Interpolate, tick)));
        const float part = static_cast<float>(tick + 1) / static_cast<float>(Interval);
        CHECK(rig.IsArm(First + (Second - First) * part) && !rig.IsStill());
        CHECK(finalized == 2 + tick);
    }

    for (uint32 tick = 0; tick < Interval + 1; ++tick) {
        REQUIRE(plain.Tick(Step));
    }

    CHECK(rig.ArmX() == plain.ArmX());
    // 다음 계산은 지금 보이는 pose에서 이어진다.
    constexpr float Third = ReferenceArm + 7.0f * ArmPerStep;
    REQUIRE(rig.TickWith(Step, StepOf(Mode::Interpolate, 0)));
    CHECK(rig.IsArm(Second + (Third - Second) / static_cast<float>(Interval)));
    // 도중에 매 프레임으로 바뀌면 바로 지금 pose가 된다.
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(ReferenceArm + 7.0f * ArmPerStep));
}

// 관절은 호를 그리며 움직인다. arm이 도중에 짧아지지 않고, 회전은 짧은 쪽으로 돈다.
TEST(SkeletalMeshPoseUpdate_InterpolatesLocalRotation) {
    for (const float sign : {1.0f, -1.0f}) {
        PoseRig rig;
        REQUIRE(rig.ready);
        const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
        REQUIRE(data);
        // root를 Z축으로 90도 돌린다.
        const float half = math::Sqrt(0.5f);
        EditClip(data->clips[0]).playback.tracks[Root].rotation[0] =
            Quat(0.0f, 0.0f, half * sign, half * sign);
        const MutableComposition start = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm);
        REQUIRE(rig.Apply(Attack, data) && rig.Apply(Wave, start));
        REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
        CHECK(rig.IsPose(0.0f, PlayedArm));
        REQUIRE(!rig.Play(Attack).IsNull());
        REQUIRE(rig.TickWith(0.5, MakeStep(Mode::Interpolate, true, 0.5f)));
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            const Vec3 arm = c.ComponentSpaceTransforms()[Arm].translation;
            const float side = PlayedArm * math::Sqrt(0.5f);
            return Near(arm.x, side, Tolerance) && Near(arm.y, side, Tolerance);
        }));
        REQUIRE(rig.TickWith(0.0, MakeStep(Mode::Interpolate, false)));
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            const Vec3 arm = c.ComponentSpaceTransforms()[Arm].translation;
            return Near(arm.x, 0.0f, Tolerance) && Near(arm.y, PlayedArm, Tolerance);
        }));
    }
}

// 커브와 morph도 함께 옮긴다. 읽는 쪽은 보이는 값을 받는다.
TEST(SkeletalMeshPoseUpdate_InterpolatesCurves) {
    constexpr float PlayedMorph = 0.25f;
    PoseRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(Step) &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm, PlayedMorph)));
    CHECK(rig.IsMorph(ClipMorph));
    REQUIRE(!rig.Play(Attack).IsNull());
    const auto shows = [&](float morph) noexcept {
        return rig.IsMorph(morph) && rig.With([&](SkeletalMeshComponent& c) noexcept {
            const SkeletalMeshPoseView view = c.PoseView();
            return view.curves != nullptr && Near(view.curves->Get(rig.N("m0")), morph, Tolerance);
        });
    };
    REQUIRE(rig.TickWith(0.5, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsPose(PlayedRoot * 0.5f, (ReferenceArm + PlayedArm) * 0.5f));
    CHECK(shows((ClipMorph + PlayedMorph) * 0.5f));
    REQUIRE(rig.TickWith(0.0, MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsPose(PlayedRoot, PlayedArm) && shows(PlayedMorph));

    // 그대로 둔 Tick에도 게임이 바꾼 morph는 보낸다. 앞의 움직임을 정리한 뒤에는 쓰지 않는다.
    const PoseUpdateStep skip = MakeStep(Mode::Hold, false);
    REQUIRE(rig.TickWith(0.0, skip) && rig.TickWith(0.0, skip));
    CHECK(rig.SkinnedFrame() < rig.frame);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetMorphTarget(rig.N("m0"), 1.0f).IsOk();
    }));
    REQUIRE(rig.TickWith(0.0, skip));
    CHECK(rig.IsMorph(1.0f) && rig.SkinnedFrame() == rig.frame);
}

// step은 Tick 한 번에만 쓴다.
TEST(SkeletalMeshPoseUpdate_StepIsUsedOnce) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, false)));
    CHECK(rig.IsArm(ReferenceArm + ArmPerStep));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsArm(ReferenceArm + 3.0f * ArmPerStep));
}

// Tick 밖에서 시간을 옮기거나 pose를 계산하면 다음 Tick에 바로 계산한다.
TEST(SkeletalMeshPoseUpdate_FreshAfterSeek) {
    for (const Mode mode : {Mode::Hold, Mode::Interpolate}) {
        const PoseUpdateStep skip = MakeStep(mode, false, mode == Mode::Interpolate ? 0.5f : 1.0f);
        PoseRig rig;
        REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step) && rig.TickWith(Step, skip));
        CHECK(rig.IsArm(ReferenceArm + ArmPerStep));
        if (mode == Mode::Interpolate) {
            // 뒤처진 채로 옮긴다.
            REQUIRE(rig.TickWith(Step, MakeStep(mode, true, 0.5f)));
            CHECK(rig.IsArm(ReferenceArm + 2.0f * ArmPerStep));
        }

        REQUIRE(rig.With(
            [](SkeletalMeshComponent& c) noexcept { return c.SetPosition(0.5f, false).IsOk(); }));
        REQUIRE(rig.TickWith(Step, skip));
        CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep));
        REQUIRE(rig.TickWith(Step, skip));
        CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep));

        // 직접 계산하면 그 자리에서 보인다.
        REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { c.RefreshBoneTransforms(); }));
        CHECK(rig.IsArm(ReferenceArm + 6.0f * ArmPerStep));
        REQUIRE(rig.TickWith(Step, skip));
        CHECK(rig.IsArm(ReferenceArm + 7.0f * ArmPerStep));
    }
}

// 필요한 본이나 메시가 바뀌면 바로 계산한다.
TEST(SkeletalMeshPoseUpdate_FreshAfterBonesChange) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    const PoseUpdateStep skip = MakeStep(Mode::Interpolate, false, 0.5f);
    const auto isFresh = [&](float steps) noexcept {
        // 바뀐 Tick에는 계산하고 그다음 Tick에는 다시 건너뛴다.
        return rig.TickWith(Step, skip) && rig.IsArm(ReferenceArm + steps * ArmPerStep) &&
               rig.TickWith(Step, skip) && rig.IsArm(ReferenceArm + steps * ArmPerStep);
    };
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.HideBone(Arm).IsOk(); }));
    CHECK(isFresh(2.0f));
    auto mesh = rig.assets.ReadWithLods(rig.fixture.allocator, 2, 0, SkeletonAsset);
    REQUIRE(mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
    }));
    CHECK(isFresh(4.0f));
    REQUIRE(
        rig.With([](SkeletalMeshComponent& c) noexcept { return c.SetForcedLodModel(2).IsOk(); }));
    CHECK(isFresh(6.0f));
}

// 화면 밖이라 계산하지 않다가 다시 보이면 오래된 pose에서 이어 가지 않는다.
TEST(SkeletalMeshPoseUpdate_FreshWhenVisibleAgain) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(Option::AlwaysTickPose);
        return true;
    }));
    // 값이 바뀌어 필요한 본을 다시 만드는 Tick이다.
    REQUIRE(rig.Tick(Step));
    rig.fixture.world->SetDedicatedServer(true);
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 2.0f * ArmPerStep));
    rig.fixture.world->SetDedicatedServer(false);
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep));
}

// 건너뛴 Tick에 마지막 재생이 끝나도 다음 계산에서 끝난 뒤의 pose가 된다.
TEST(SkeletalMeshPoseUpdate_EndsWhileSkipped) {
    for (const Mode mode : {Mode::Hold, Mode::Interpolate}) {
        PoseRig rig;
        REQUIRE(rig.ready &&
                rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
        REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(
                Option::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying);
            return true;
        }));
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(!rig.Play(Attack).IsNull() && rig.TickWith(0.5, MakeStep(mode, true)));
        CHECK(rig.IsPose(PlayedRoot, PlayedArm));
        const PoseUpdateStep skip = MakeStep(mode, false);
        REQUIRE(rig.TickWith(CompositionLength, skip));
        CHECK(rig.recorder.Has(AllEnded()) && rig.IsPose(PlayedRoot, PlayedArm));
        // 재생이 없어 보통은 계산하지 않는 Tick이다.
        REQUIRE(rig.TickWith(Step, skip));
        CHECK(rig.IsPose(PlayedRoot, PlayedArm));
        REQUIRE(rig.TickWith(Step, MakeStep(mode, true)));
        CHECK(rig.IsReference());
    }
}

// Hold는 여러 프레임의 움직임을 모션 벡터에 넣지 않는다. 다른 방식은 넣는다.
TEST(SkeletalMeshPoseUpdate_MotionVectors) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step) && rig.Tick(Step));
    CHECK(!rig.IsStill());
    // 앞 Tick의 움직임이 남지 않게 한 번 맞춘 뒤에는 쓰지 않는다.
    const PoseUpdateStep skip = MakeStep(Mode::Hold, false);
    REQUIRE(rig.TickWith(Step, skip));
    const uint64 settled = rig.frame;
    CHECK(rig.IsStill() && rig.SkinnedFrame() == settled);
    REQUIRE(rig.TickWith(Step, skip));
    CHECK(rig.SkinnedFrame() == settled);
    // 간격 2여도 바로 앞 프레임에 쓴 행렬에서 움직인 것으로 보지 않는다.
    for (uint32 pair = 0; pair < 3; ++pair) {
        const float before = rig.ArmX();
        REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, true)));
        CHECK(rig.IsStill() && rig.ArmX() != before && rig.SkinnedFrame() == rig.frame);
        // 이전 행렬을 이미 맞췄으므로 다음 Tick에는 쓰지 않는다.
        REQUIRE(rig.TickWith(Step, skip));
        CHECK(rig.IsStill() && rig.SkinnedFrame() + 1 == rig.frame);
    }
}

// 따르는 컴포넌트는 leader의 pose가 바뀐 프레임에만 복사한다. 모션 벡터도 leader와 같다.
TEST(SkeletalMeshPoseUpdate_Follower) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    const ObjectHandle leader = rig.component;
    const ObjectHandle follower = rig.fixture.AddMesh();
    rig.component = follower;
    REQUIRE(!follower.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(leader).IsOk();
            }));
    const auto tickBoth = [&](const PoseUpdateStep& step) noexcept {
        rig.component = leader;
        const bool ticked = rig.TickWith(Step, step);
        --rig.frame;
        rig.component = follower;
        // 따르는 컴포넌트가 받은 step은 버린다.
        return ticked && rig.TickWith(Step, MakeStep(Mode::Hold, false));
    };
    REQUIRE(tickBoth({}) && tickBoth({}));
    CHECK(rig.IsArm(ReferenceArm + 3.0f * ArmPerStep) && !rig.IsStill());
    const PoseUpdateStep skip = MakeStep(Mode::Hold, false);
    REQUIRE(tickBoth(skip));
    const uint64 settled = rig.frame;
    CHECK(rig.IsStill() && rig.SkinnedFrame() == settled);
    REQUIRE(tickBoth(skip));
    CHECK(rig.IsArm(ReferenceArm + 3.0f * ArmPerStep) && rig.SkinnedFrame() == settled);
    REQUIRE(tickBoth(MakeStep(Mode::Hold, true)));
    CHECK(rig.IsArm(ReferenceArm + 6.0f * ArmPerStep) && rig.IsStill() &&
          rig.SkinnedFrame() == rig.frame);
    // 보간하는 leader도 그대로 따른다.
    REQUIRE(tickBoth(MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 6.5f * ArmPerStep));
    REQUIRE(tickBoth(MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsArm(ReferenceArm + 7.0f * ArmPerStep));
    // leader가 숨긴 본은 pose가 그대로여도 옮긴다.
    REQUIRE(tickBoth(skip) && tickBoth(skip));
    rig.component = leader;
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.HideBone(Arm).IsOk(); }));
    REQUIRE(tickBoth(skip));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.IsBoneHidden(Arm); }));
    CHECK(rig.SkinnedFrame() == rig.frame);

    // 끊은 뒤에는 이어 갈 pose가 없어 바로 계산한다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(ObjectHandle{}).IsOk();
    }));
    CHECK(rig.IsReference());
    REQUIRE(rig.PlayMoving() && rig.TickWith(Step, MakeStep(Mode::Interpolate, false, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + ArmPerStep));
}

// 보이지 않는 동안 skinning을 미룬 follower도 그사이 버린 움직임을 모션 벡터에 넣지 않는다.
TEST(SkeletalMeshPoseUpdate_HiddenFollower) {
    for (const bool wasHeld : {false, true}) {
        PoseRig rig;
        REQUIRE(rig.ready && rig.PlayMoving() && rig.Edit([](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(Option::AlwaysTickPoseAndRefreshBones);
        }));
        const ObjectHandle leader = rig.component;
        const ObjectHandle follower = rig.fixture.AddMesh();
        rig.component = follower;
        REQUIRE(!follower.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
                rig.With([&](SkeletalMeshComponent& c) noexcept {
                    c.SetVisibilityBasedPoseTick(Option::AlwaysTickPose);
                    return c.SetLeaderPoseComponent(leader).IsOk();
                }));
        const auto tickBoth = [&](const PoseUpdateStep& step) noexcept {
            rig.component = leader;
            const bool ticked = rig.TickWith(Step, step);
            --rig.frame;
            rig.component = follower;
            return ticked && rig.Tick(Step);
        };
        REQUIRE(tickBoth({}) && tickBoth({}));
        CHECK(!rig.IsStill());
        const uint64 shown = rig.frame;
        rig.fixture.world->SetDedicatedServer(true);
        REQUIRE(tickBoth(MakeStep(wasHeld ? Mode::Hold : Mode::EveryFrame, true)) && tickBoth({}));
        CHECK(rig.IsArm(ReferenceArm + 4.0f * ArmPerStep) && rig.SkinnedFrame() == shown);
        rig.fixture.world->SetDedicatedServer(false);
        REQUIRE(tickBoth({}));
        CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep) && rig.SkinnedFrame() == rig.frame);
        CHECK(rig.IsStill() == wasHeld);
    }
}

// 본에 붙은 자식은 보이는 pose를 따른다.
TEST(SkeletalMeshPoseUpdate_AttachedChild) {
    PoseRig rig;
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    ObjectHandle owner;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        owner = c.GetOwner();
        return true;
    }));
    auto added = rig.fixture.world->AddComponent<SceneComponent>(owner);
    REQUIRE(added);
    const ObjectHandle child = added.Value();
    auto attached = rig.fixture.world->With<SceneComponent>(child, [&](SceneComponent& c) noexcept {
        return c.AttachTo(rig.component, AttachmentRules::SnapToTargetNotIncludingScale(), "arm")
            .IsOk();
    });
    REQUIRE(attached && attached.Value());
    const auto childAt = [&](float x) noexcept {
        auto at = rig.fixture.world->With<SceneComponent>(
            child, [](const SceneComponent& c) noexcept { return c.WorldLocation().x; });
        return at && Near(static_cast<float>(at.Value()), x, Tolerance);
    };
    CHECK(childAt(ReferenceArm + ArmPerStep));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(childAt(ReferenceArm + 1.5f * ArmPerStep));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false)));
    CHECK(childAt(ReferenceArm + 2.0f * ArmPerStep));
}

// 관성 블렌드의 시간은 계산한 두 순간의 차이다. 두 배 긴 프레임으로 매번 계산한 것과 같다.
TEST(SkeletalMeshPoseUpdate_InertialBlend) {
    PoseRig plain;
    PoseRig skipping;
    for (PoseRig* rig : {&plain, &skipping}) {
        REQUIRE(rig->ready && rig->PlayMoving());
        const MutableComposition data = rig->Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
        REQUIRE(data);
        data->blendIn.mode = CompositionBlendMode::Inertial;
        data->blendIn.time = 1.0f;
        REQUIRE(rig->Apply(Attack, data));
    }

    const auto advance = [&]() noexcept {
        return plain.Tick(Step) && skipping.TickWith(Step * 0.5, MakeStep(Mode::Hold, false)) &&
               skipping.TickWith(Step * 0.5, MakeStep(Mode::Hold, true));
    };
    REQUIRE(advance() && advance());
    REQUIRE(!plain.Play(Attack).IsNull() && !skipping.Play(Attack).IsNull());
    for (uint32 turn = 0; turn < 6; ++turn) {
        REQUIRE(advance());
        CHECK(Near(skipping.ArmX(), plain.ArmX(), Tolerance));
        CHECK(!skipping.IsArm(PlayedRoot + PlayedArm));
    }
}

// Actor는 pose를 건너뛰어도 매 프레임 같은 만큼 움직인다.
TEST(SkeletalMeshPoseUpdate_RootMotion) {
    StepRig<root_motion_fixture::MotionRig> plain;
    StepRig<root_motion_fixture::MotionRig> skipping;
    for (auto* rig : {&plain, &skipping}) {
        REQUIRE(rig->ready && rig->Apply(Attack, rig->Moving()));
        rig->SetMode(root_motion_fixture::Mode::AnimationCompositionsOnly);
        REQUIRE(!rig->Play(Attack).IsNull());
    }

    for (uint32 tick = 0; tick < 12; ++tick) {
        REQUIRE(plain.Tick(Step) && skipping.TickWith(Step, StepOf(Mode::Interpolate, tick)));
        CHECK(plain.ActorX() == skipping.ActorX());
    }

    CHECK(plain.ActorX() > 0.0f);
}

#if ROCKS_WITH_EDITOR_DATA
// 에디터가 진행하는 시간은 step을 쓰지 않고, 다음 Tick의 step을 남겨 둔다.
TEST(SkeletalMeshPoseUpdate_EditorAdvance) {
    PoseRig rig(WorldKind::Editor);
    REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
    rig.Next(MakeStep(Mode::Hold, false));
    REQUIRE(
        rig.With([](SkeletalMeshComponent& c) noexcept { return c.AdvanceInEditor(Step).IsOk(); }));
    CHECK(rig.IsArm(ReferenceArm + 2.0f * ArmPerStep));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsArm(ReferenceArm + 2.0f * ArmPerStep));
}
#endif

// 처음 보간할 때 할당에 실패하면 보간하지 않고 바로 계산한 pose가 된다. 그 뒤에는 할당하지 않는다.
TEST(SkeletalMeshPoseUpdate_Allocations) {
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PoseRig rig;
        REQUIRE(rig.ready && rig.PlayMoving() && rig.Tick(Step));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        const PoseUpdateStep step = MakeStep(Mode::Interpolate, true, 0.5f);
        allocator.FailOnAttempt(attempt);
        REQUIRE(rig.TickWith(Step, step));
        allocator.DisableFailure();
        if (rig.IsArm(ReferenceArm + 2.0f * ArmPerStep)) {
            ++failures;
            // 다음 계산은 다시 준비해 보간한다.
            REQUIRE(rig.TickWith(Step, step));
            CHECK(rig.IsArm(ReferenceArm + 2.5f * ArmPerStep));
            continue;
        }

        CHECK(rig.IsArm(ReferenceArm + 1.5f * ArmPerStep));
        const uint64 before = allocator.Attempts();
        for (uint32 tick = 0; tick < 2 * Interval; ++tick) {
            REQUIRE(rig.TickWith(0.0, StepOf(Mode::Interpolate, tick)));
        }

        CHECK(allocator.Attempts() == before);
        break;
    }

    // 보이는 pose, 그 본, 그 커브다.
    CHECK(failures == 3);
}

// 물리 body는 보이는 pose를 따른다. 물리로 섞는 동안에는 step과 상관없이 매 Tick 계산한다.
TEST(SkeletalMeshPoseUpdate_Physics) {
    using ragdoll_test_support::FrameSeconds;
    using ragdoll_test_support::HandBody;
    constexpr float Hand = ReferenceArm + static_cast<float>(ragdoll_test_support::BoneSpacing);
    constexpr float ArmPerFrame = 30.0f * static_cast<float>(FrameSeconds);
    Ragdoll rig;
    REQUIRE(rig.ready);
    const ObjectHandle mesh =
        rig.Spawn([](SkeletalMeshComponent& c) noexcept { c.SetEnableGravity(false); });
    REQUIRE(!mesh.IsNull());
    auto shared =
        SharedPtr<SkinnedMeshShared>::TryMake(rig.fixture.allocator, rig.fixture.allocator);
    auto borrowed = rig.assets.Write();
    REQUIRE(shared && borrowed);
    SkeletalMesh* source = skinned_mesh_component_tests_file::Get(borrowed.Value());
    REQUIRE(source != nullptr && ReadSkinnedMeshShared(*source, rig.assets.skeleton, nullptr,
                                                       &rig.assets.registry, *shared.Value()));
    shared.Value()->skeleton = SkeletonAsset;
    shared.Value()->physicsAsset = rig.MakePhysics();
    auto clip = mesh_fixture::MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton,
                                               rig.assets.Intern("m0"));
    SoftObjectRef<AnimationAsset> reference(rig.fixture.allocator);
    REQUIRE(clip && reference.TryAssign(ClipAsset, {}));
    const auto next = [&](const PoseUpdateStep& step) noexcept {
        rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept {
            (c.*(&StepAccess::SetPoseUpdateStep))(step);
        });
        rig.Frames(1);
    };
    const auto handAt = [&](float x) noexcept {
        PhysicsBodyHandle body;
        rig.Inspect(mesh,
                    [&](SkeletalMeshComponent& c) noexcept { body = c.PhysicsBodies()[HandBody]; });
        return Near(static_cast<float>(rig.Read(body).location.x), x, 0.01f);
    };
    rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept {
        REQUIRE(c.ApplyLoadedSkinnedMesh(HeroAsset,
                                         SharedPtr<const SkinnedMeshShared>(Move(shared.Value()))));
        c.SetAllBodiesSimulatePhysics(false);
        REQUIRE(c.PlayAnimation(reference, true) && c.ApplyLoadedClip(ClipAsset, clip));
        CHECK(!c.ShouldBlendPhysicsBones());
    });
    next({});
    CHECK(handAt(Hand + ArmPerFrame));
    next(MakeStep(Mode::Hold, false));
    CHECK(handAt(Hand + ArmPerFrame));
    next(MakeStep(Mode::Interpolate, true, 0.5f));
    CHECK(handAt(Hand + 2.0f * ArmPerFrame));
    next(MakeStep(Mode::Interpolate, false));
    CHECK(handAt(Hand + 3.0f * ArmPerFrame));

    // 켜면 body는 계산한 Tick에 계산한 pose로만 간다. 화면은 그대로 보간한다.
    const auto armAt = [&](float x) noexcept {
        float arm = -1.0f;
        rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept {
            arm = c.ComponentSpaceTransforms()[Arm].translation.x;
        });
        return Near(arm, x, Tolerance);
    };
    rig.Inspect(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetSkipKinematicUpdateWhenInterpolating(true);
    });
    next(MakeStep(Mode::Interpolate, true, 0.5f));
    CHECK(handAt(Hand + 5.0f * ArmPerFrame) && armAt(ReferenceArm + 4.0f * ArmPerFrame));
    next(MakeStep(Mode::Interpolate, false, 0.5f));
    CHECK(handAt(Hand + 5.0f * ArmPerFrame) && armAt(ReferenceArm + 4.5f * ArmPerFrame));
    next(MakeStep(Mode::Interpolate, false));
    CHECK(handAt(Hand + 5.0f * ArmPerFrame) && armAt(ReferenceArm + 5.0f * ArmPerFrame));
    // 보간하지 않는 Tick은 평소와 같다.
    next({});
    CHECK(handAt(Hand + 9.0f * ArmPerFrame) && armAt(ReferenceArm + 9.0f * ArmPerFrame));

    rig.Inspect(mesh, [](SkeletalMeshComponent& c) noexcept {
        c.SetSimulatePhysics(true);
        CHECK(c.ShouldBlendPhysicsBones());
    });
    for (uint32 tick = 0; tick < 3; ++tick) {
        next(MakeStep(Mode::Hold, false));
        rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(Near(c.AnimationComponentPose()[Arm].translation.x,
                       ReferenceArm + 30.0f * c.Position(), Tolerance));
        });
    }

    // 래그돌을 끈 Tick에는 건너뛰라고 해도 지금 시간의 pose로 돌아오고, 그다음부터 건너뛴다.
    uint32 finalized = 0;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept {
        c.SetSimulatePhysics(false);
        CHECK(!c.ShouldBlendPhysicsBones());
        CHECK(c.RegisterOnBoneTransformsFinalized(
                   Delegate<void()>::CreateLambda([&finalized]() noexcept { ++finalized; }))
                  .IsOk());
    });
    next(MakeStep(Mode::Hold, false));
    float seconds = 0.0f;
    rig.Inspect(mesh, [&](SkeletalMeshComponent& c) noexcept { seconds = c.Position(); });
    CHECK(armAt(ReferenceArm + 30.0f * seconds) && handAt(Hand + 30.0f * seconds));
    CHECK(finalized == 1);
    next(MakeStep(Mode::Hold, false));
    CHECK(armAt(ReferenceArm + 30.0f * seconds) && handAt(Hand + 30.0f * seconds));
    CHECK(finalized == 1);
}

} // namespace skeletal_mesh_pose_update_tests_file
} // namespace rocks::test
