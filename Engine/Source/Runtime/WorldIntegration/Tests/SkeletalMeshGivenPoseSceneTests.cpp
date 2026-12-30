#include "GivenPoseRig.h"
#include "PhysicsPoseRig.h"
#include "RootMotionRig.h"

#include <Base/InitializerList.h>

// 준 pose와 메시의 나머지 기능이다(Docs/Design/ControlRig 12.4절): 후처리, 본의 질의, leader,
// 건너뛰는 프레임, 메시 바꾸기, root motion, 물리 body, 다시 만든 객체.
namespace rocks::test {
namespace skeletal_mesh_given_pose_scene_tests_file {

using namespace given_pose_fixture;

// 필요한 본만 물은 답이 화면과 같은지다.
bool AnswersAsShown(PlayRig& rig) noexcept {
    return rig.With([](SkeletalMeshComponent& c) noexcept {
        constexpr uint16 Bones[] = {Arm, Root};
        Transform3f at[2];
        const Span<const Transform3f> shown = c.ComponentSpaceTransforms();
        return c.EvaluateAnimationBones(Bones, at).IsOk() &&
               Near(at[0].translation.x, shown[Arm].translation.x, Tolerance) &&
               Near(at[1].translation.x, shown[Root].translation.x, Tolerance);
    });
}

// 후처리 그래프는 받은 pose를 고친다. 주 그래프와 같은 그래프여도 지금은 한 번만 돌므로 쓴다.
TEST(SkeletalMeshGivenPose_PostProcess) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.UsePost() && rig.Take() && rig.Give() && rig.Tick(Step));
    CHECK(rig.IsPose(GivenRoot, GivenArm + PostArm) && rig.IsMorph(GivenMorph));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsPose(GivenRoot, GivenArm + PostArm));
    CHECK(AnswersAsShown(rig));
    REQUIRE(rig.EnablePost(false) && rig.Tick(Step));
    CHECK(rig.IsGiven());

    PlayRig same;
    REQUIRE(same.ready && same.SetGraph(PostAsset) && same.SetPost(PostAsset));
    CHECK(same.ApplyPostError(same.NewPost()) == ErrorCode::InvalidArgument);
    REQUIRE(same.Take() && same.Give() && same.ApplyPost(same.NewPost()) && same.Tick(Step));
    CHECK(same.IsPose(GivenRoot, GivenArm + PostArm));
    REQUIRE(same.Release());
    CHECK(!same.IsPostPlaying());
}

TEST(SkeletalMeshGivenPose_BoneQueries) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Step) && rig.Take() && rig.Give());
    REQUIRE(rig.Tick(Step));
    CHECK(AnswersAsShown(rig) && rig.IsGiven());
    // 참조 pose를 강제하면 준 pose도 보이지 않는다.
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { c.SetForceRefPose(true); }) &&
            rig.Tick(Step));
    CHECK(rig.IsReference() && AnswersAsShown(rig));
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept {
        c.SetForceRefPose(false);
        c.SetAllowAnimCurveEvaluation(false);
    }) && rig.Tick(Step));
    CHECK(rig.IsPose(GivenRoot, GivenArm) && rig.IsMorph(0.0f));
}

// 따르는 메시의 pose가 이긴다. 그만두면 준 pose가 다시 보인다.
TEST(SkeletalMeshGivenPose_LeaderWins) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.HoldClip(1.0f) && rig.Tick(Step));
    const ObjectHandle leader = rig.component;
    const ObjectHandle follower = rig.fixture.AddMesh();
    rig.component = follower;
    const auto follow = [&](ObjectHandle target) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetLeaderPoseComponent(target).IsOk();
        });
    };
    REQUIRE(!follower.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) &&
            follow(leader));
    CHECK(rig.TakeError(rig.source) == ErrorCode::Unsupported);
    REQUIRE(follow({}) && rig.Take() && rig.Give() && rig.Tick(Step));
    CHECK(rig.IsPose(GivenRoot, GivenArm));
    REQUIRE(follow(leader) && rig.Give() && rig.Tick(Step));
    CHECK(rig.IsArm(ReferenceArm + 30.0f) && rig.Source() == rig.source);
    REQUIRE(follow({}) && rig.Tick(Step));
    CHECK(rig.IsPose(GivenRoot, GivenArm));
}

// 건너뛰고 보간하는 프레임은 재생할 때와 같다. 필요한 본이 바뀌면 지금 받은 pose로 바로 계산한다.
TEST(SkeletalMeshGivenPose_SkippedFrames) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.Take() && rig.Give(0.0f, 20.0f) && rig.Tick(Step));
    REQUIRE(rig.Give(0.0f, 40.0f) && rig.TickWith(Step, MakeStep(StepMode::Hold, false)));
    CHECK(rig.IsPose(0.0f, 20.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(StepMode::Interpolate, true, 0.5f)));
    CHECK(rig.IsPose(0.0f, 30.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(StepMode::Interpolate, false)));
    CHECK(rig.IsPose(0.0f, 40.0f));
    REQUIRE(rig.Give(0.0f, 60.0f) && rig.TickWith(Step, MakeStep(StepMode::Hold, false)));
    CHECK(rig.IsPose(0.0f, 40.0f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept { return c.HideBone(Arm).IsOk(); }));
    REQUIRE(rig.TickWith(Step, MakeStep(StepMode::Hold, false)));
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { CHECK(c.UnHideBone(Arm)); }));
    REQUIRE(rig.TickWith(Step, MakeStep(StepMode::Hold, false)));
    CHECK(rig.IsPose(0.0f, 60.0f));

    // 새로 잡거나 놓은 프레임은 건너뛰거나 잇지 않는다.
    REQUIRE(rig.Release() && rig.HoldClip(1.0f) && rig.Tick(Step) && rig.Take() && rig.Give());
    REQUIRE(rig.TickWith(Step, MakeStep(StepMode::Interpolate, false, 0.5f)));
    CHECK(rig.IsPose(GivenRoot, GivenArm));
}

// 메시를 바꾸면 준 pose를 버린다. 자리는 남아서 메시가 스스로 재생하지 않는다.
TEST(SkeletalMeshGivenPose_MeshChanges) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Step) && rig.Take() && rig.Give() &&
            rig.Tick(Step) && rig.IsGiven());
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsReference() && rig.Source() == rig.source);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsReference() && !rig.IsGraphPlaying());
    REQUIRE(rig.Give() && rig.Tick(Step));
    CHECK(rig.IsGiven());
    // 메시를 비운 동안에는 줄 수 없다.
    REQUIRE(rig.SetMesh(AssetId{}));
    CHECK(rig.GiveError(rig.source, 0.0f, 0.0f) == ErrorCode::NotReady);
    REQUIRE(rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset) && rig.Give() && rig.Tick(Step));
    CHECK(rig.IsGiven());
}

// 받은 pose에는 움직임이 없다. 앞서 모은 것도 버린다.
TEST(SkeletalMeshGivenPose_NoRootMotion) {
    using MotionRig = GivenRig<root_motion_fixture::MotionRig>;
    for (const RootMotionMode mode :
         {RootMotionMode::Everything, RootMotionMode::AnimationCompositionsOnly}) {
        MotionRig rig;
        const MutableComposition moving = rig.Moving();
        REQUIRE(rig.ready && moving && rig.Apply(Attack, moving));
        rig.SetMode(mode);
        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(Step) && rig.IsPlayingRootMotion());
        const float at = rig.ActorX();
        CHECK(at > 0.0f);
        REQUIRE(rig.Take() && rig.Give());
        CHECK(!rig.IsPlayingRootMotion() && rig.Advance(Step) == -1.0f);
        REQUIRE(rig.Tick(Step) && rig.Tick(Step));
        CHECK(rig.ActorX() == at && rig.IsPose(GivenRoot, GivenArm));
        CHECK(rig.With(
            [](SkeletalMeshComponent& c) noexcept { return c.RootMotionSources().IsEmpty(); }));
        REQUIRE(rig.Release() && !rig.Play(Attack).IsNull() && rig.Tick(Step));
        CHECK(rig.ActorX() > at);
    }
}

// 시뮬레이션하지 않는 물리 body는 받은 pose를 따른다. 끄고 켜도 이어진다.
TEST(SkeletalMeshGivenPose_BodiesFollow) {
    using ragdoll_test_support::HandBody;
    PhysicsPoseRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle source = rig.fixture.AddMesh();
    REQUIRE(!source.IsNull());
    const auto give = [&](float moved) noexcept {
        bool isGiven = false;
        rig.Inspect(rig.mesh, [&](SkeletalMeshComponent& c) noexcept {
            Array<Transform3f> local(rig.fixture.allocator);
            const PoseChannels channels(rig.fixture.allocator);
            if (!local.TryAppend(c.LoadedSkinnedMesh()->bones.ReferenceLocal())) {
                return;
            }

            local[Arm].translation.x += moved;
            isGiven =
                c.TakePose(source).IsOk() && c.GivePose(source, local.View(), channels).IsOk();
        });
        rig.Frames(1);
        return isGiven;
    };
    const auto hand = [&]() noexcept {
        PhysicsBodyHandle body;
        rig.Inspect(rig.mesh,
                    [&](SkeletalMeshComponent& c) noexcept { body = c.PhysicsBodies()[HandBody]; });
        return static_cast<float>(rig.Read(body).location.x);
    };
    REQUIRE(give(0.0f));
    const float before = hand();
    REQUIRE(give(25.0f));
    CHECK(Near(hand(), before + 25.0f, 0.01f));
}

// 스크립트를 다시 읽어 주는 쪽이 새 객체가 되면 새것이 이어서 준다.
TEST(SkeletalMeshGivenPose_FollowsRegeneratedSources) {
    struct RemapAccess : SkeletalMeshComponent {
        using SkeletalMeshComponent::RemapRegenerationHandles;
    };
    struct Pair {
        ObjectHandle from;
        ObjectHandle to;
    };
    PlayRig rig;
    REQUIRE(rig.ready && rig.Take() && rig.Give());
    Pair pair{rig.source, rig.fixture.AddMesh()};
    REQUIRE(!pair.to.IsNull());
    const auto remap = [](void* user, ObjectHandle old) noexcept -> ObjectHandle {
        const Pair& pair = *static_cast<const Pair*>(user);
        return old == pair.from ? pair.to : old;
    };
    uint32 changed = 0;
    REQUIRE(rig.Edit([&](SkeletalMeshComponent& c) noexcept {
        changed = (c.*(&RemapAccess::RemapRegenerationHandles))(remap, &pair);
    }));
    CHECK(changed == 1 && rig.Source() == pair.to);
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsGiven());
    CHECK(rig.GiveError(rig.source, 0.0f, 0.0f) == ErrorCode::StaleHandle);
    CHECK(rig.GiveError(pair.to, 0.0f, 50.0f) == ErrorCode::None);
}

// 받는 메시가 먼저 없어져도, 주는 쪽이 나중에 놓아도 된다.
TEST(SkeletalMeshGivenPose_DestroyedMesh) {
    PlayRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Take() && rig.Give() && rig.Tick(Step));
    World& world = *rig.fixture.world;
    REQUIRE(world.DestroyComponent(rig.component));
    // 정리하기 전에 놓아도 재생을 다시 시작하지 않는다.
    REQUIRE(rig.Release());
    CHECK(!rig.IsGraphPlaying() && rig.Source().IsNull());
    CHECK(rig.TakeError(rig.source) == ErrorCode::NotReady);
    REQUIRE(world.Tick(Step));
    CHECK(!rig.Edit([](SkeletalMeshComponent&) noexcept {}));
}

} // namespace skeletal_mesh_given_pose_scene_tests_file
} // namespace rocks::test
