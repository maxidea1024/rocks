#include "../Private/PoseRetargetAnimationSettings.h"
#include "RetargetNodeTestScene.h"

#include <IkRigAnimation/Tests/IkRigComponentTestScene.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// World에서 다른 메시에 붙은 메시가 그 자세를 옮겨 받는지 본다(Docs/Design/PoseRetarget 5.3·5.6절).
namespace pose_retarget_node_world_tests {

using namespace ik_rig_component_test;
using pose_retarget_node_test::FollowLog;
using pose_retarget_node_test::FollowStep;

constexpr AssetId TargetGraphAsset{Guid{0x5052544700000000ull, 1}};

struct TargetOptions {
    // 대상의 그래프를 후처리로 재생한다. 그러면 본 그래프는 없다.
    bool isPostProcess = false;
};

// 원본은 IK 목표로 arm을 마음대로 움직이는 메시(ComponentScene)이고, 대상은 그 자세를
// FollowStep으로 받는 메시다. 대상을 먼저 만들므로 순서를 정하지 않으면 한 프레임 늦는다.
struct WorldScene : ComponentScene {
    explicit WorldScene(const TargetOptions& chosen = {}) noexcept : log(allocator) {
        ready = ready && RegisterPoseRetargetAnimationSettings(*settings.context) &&
                settings.context->Sync() &&
                nodes.Register(PoseRetargetAnimationNodeType(), ModuleLease()).IsOk();
        targetGraph = ready ? MakeTargetGraph(chosen) : SharedPtr<const AnimationGraphShared>();
        ready = ready && targetGraph;
        target = ready ? AddTarget(chosen) : ObjectHandle{};
        body = ready ? AddMesh(AddActor()) : ObjectHandle{};
        rig = ready ? AddRig(OwnerOf(body)) : ObjectHandle{};
        ready = ready && !target.IsNull() && !body.IsNull() && !rig.IsNull();
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        ObjectHandle owner;
        CHECK(With<SkeletalMeshComponent>(component, [&](SkeletalMeshComponent& c) noexcept {
            owner = c.GetOwner();
            return true;
        }));
        return owner;
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        return With<SceneComponent>(child,
                                    [&](SceneComponent& c) noexcept { return c.AttachTo(parent); });
    }

    // 원본의 arm을 place에 두고 한 프레임 돈다.
    void MoveSource(const Vec3d& place) noexcept {
        CHECK(SetGoal(rig, GoalAt("hand", place)));
        Frame();
    }

    bool Follows(const Vec3d& place) noexcept {
        return IsNear(Arm(target), place + FollowStep::Shift);
    }

    bool IsReferencePose() noexcept {
        return IsNear(Arm(target), ReferenceArm);
    }

    // 후처리로 재생하면 본 그래프는 없다.
    ObjectHandle AddTarget(const TargetOptions& chosen) noexcept {
        const ObjectHandle owner = AddActor();
        const auto added = world->AddComponent<SkeletalMeshComponent>(owner);
        SoftObjectRef<SkinnedAsset> mesh(allocator);
        SoftObjectRef<AnimationGraph> reference(allocator);
        const auto loaded = assets.ReadWithLods(allocator, 1, 0, mesh_fixture::SkeletonAsset);
        const bool isMade =
            added && loaded && mesh.TryAssign(mesh_fixture::VillainAsset, {}) &&
            reference.TryAssign(TargetGraphAsset, {}) &&
            With<SkeletalMeshComponent>(
                added.Value(),
                [&](SkeletalMeshComponent& c) noexcept {
                    if (!c.SetSkinnedAsset(mesh) ||
                        !c.ApplyLoadedSkinnedMesh(mesh_fixture::VillainAsset, loaded)) {
                        return false;
                    }

                    return chosen.isPostProcess
                               ? c.SetPostProcessGraph(reference) &&
                                     c.ApplyLoadedPostProcessGraph(TargetGraphAsset, targetGraph)
                               : c.SetAnimationGraph(reference) &&
                                     c.ApplyLoadedAnimationGraph(TargetGraphAsset, targetGraph);
                }) &&
            With<Actor>(owner,
                        [&](Actor& a) noexcept { return a.SetRootComponent(added.Value()); });
        CHECK(isMade);
        return isMade ? added.Value() : ObjectHandle{};
    }

    // 출력 <- Pose Retarget(부모 메시)이다.
    // 후처리면 입력 자세와 섞되 리타깃만 보인다.
    SharedPtr<const AnimationGraphShared> MakeTargetGraph(const TargetOptions& chosen) noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(allocator, allocator);
        auto retarget = SharedPtr<RetargetTemplate>::TryMake(allocator, allocator);
        auto step = FollowStep::Make(log, allocator);
        if (!made || !retarget || !step ||
            !retarget.Value()->steps.TryPushBack({.step = Move(step.Value())})) {
            return {};
        }

        auto asset = SharedPtr<PoseRetargetNodeAsset>::TryMake(
            allocator, SharedPtr<const RetargetTemplate>(Move(retarget.Value())),
            Array<PoseRetargetNodeAsset::GameValue>(allocator));
        AnimationGraphShared& data = *made.Value();
        data.skeleton = mesh_fixture::SkeletonAsset;
        TableBuilder t(allocator);
        if (!asset ||
            !data.nodeAssets.TryPushBack(
                SharedPtr<const AnimationNodeAsset>(Move(asset.Value()))) ||
            !t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::NodeAsset, NodeAssetGuid(0)})) {
            return {};
        }

        (void)t.Pose(AnimationOutputNodeKey, {1});
        if (chosen.isPostProcess) {
            (void)t.Pose(AnimationTwoWayBlendNodeKey, {3, 2}, {t.Constant(0.0f)});
            AddInputPose(t);
        }

        (void)t.Pose(PoseRetargetNodeKey, {});
        t.Properties<AnimationPoseRetargetProperties>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteGuid("retarget", NodeAssetGuid(0));
        });
        auto program = LinkAnimationProgram(t.tables, nodes, assets.names, allocator);
        CHECK(program);
        if (!program) {
            return {};
        }

        data.program = Move(program.Value());
        return SharedPtr<const AnimationGraphShared>(Move(made.Value()));
    }

    FollowLog log;
    SharedPtr<const AnimationGraphShared> targetGraph;
    ObjectHandle target;
    // 원본의 메시와 그것을 움직이는 목표다.
    ObjectHandle body;
    ObjectHandle rig;
};

constexpr Vec3d Places[] = {Vec3d(12.0, 5.0, 7.0), Vec3d(-3.0, 8.0, 2.0), Vec3d(4.0, 0.0, -6.0)};

// 원본의 자세를 같은 프레임에 받는다. 사이에 Tick하지 않는 컴포넌트가 있어도 같다.
TEST(PoseRetargetWorld_FollowsInTheSameFrame) {
    for (const bool hasMiddle : {false, true}) {
        WorldScene scene;
        REQUIRE(scene.ready);
        ObjectHandle parent = scene.body;
        if (hasMiddle) {
            const auto middle =
                scene.world->AddComponent<SceneComponent>(scene.OwnerOf(scene.target));
            REQUIRE((middle && scene.Attach(middle.Value(), scene.body)));
            parent = middle.Value();
        }

        REQUIRE(scene.Attach(scene.target, parent));
        // 순서는 처음 평가할 때 정해진다.
        scene.Frame();
        for (const Vec3d& place : Places) {
            scene.MoveSource(place);
            CHECK(IsNear(scene.Arm(scene.body), place));
            CHECK(scene.Follows(place));
        }

        CHECK(scene.log.binds == 1 && scene.log.deltaSeconds == FrameSeconds);
    }
}

TEST(PoseRetargetWorld_FollowsTheMeshItIsAttachedToNow) {
    test::script_world::Logs logs;
    WorldScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Attach(scene.target, scene.body));
    scene.Frame();
    scene.MoveSource(Places[0]);
    CHECK(scene.Follows(Places[0]));

    // 다른 메시에 옮겨 붙으면 다음 프레임부터 그것을 따르고, 순서도 옮겨 간다.
    const ObjectHandle other = scene.AddMesh(scene.AddActor());
    const ObjectHandle otherRig = scene.AddRig(scene.OwnerOf(other));
    REQUIRE(scene.Attach(scene.target, other));
    REQUIRE(scene.SetGoal(otherRig, scene.GoalAt("hand", Places[1])));
    scene.Frame(2);
    CHECK(scene.Follows(Places[1]));
    REQUIRE(scene.SetGoal(otherRig, scene.GoalAt("hand", Places[2])));
    scene.Frame();
    CHECK(scene.Follows(Places[2]));

    // 원본이 없어지면 기준 자세다. 까닭을 한 번 알린다.
    const auto before = logs.Warnings();
    REQUIRE(scene.world->DestroyActor(scene.OwnerOf(other)));
    scene.Frame(3);
    CHECK(scene.IsReferencePose());
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("not attached to a skeletal mesh"));
}

// 원본의 메시를 읽는 동안은 알리지 않고 기준 자세로 기다린다.
TEST(PoseRetargetWorld_WaitsForTheSourceMesh) {
    test::script_world::Logs logs;
    WorldScene scene;
    REQUIRE(scene.ready);
    const auto source = scene.world->AddComponent<SkeletalMeshComponent>(scene.AddActor());
    REQUIRE((source && scene.Attach(scene.target, source.Value())));
    const auto before = logs.Warnings();
    scene.Frame(3);
    CHECK(scene.IsReferencePose() && logs.Warnings() == before);

    const auto loaded = scene.assets.ReadWithLods(scene.allocator, 1);
    SoftObjectRef<SkinnedAsset> mesh(scene.allocator);
    REQUIRE((loaded && mesh.TryAssign(mesh_fixture::HeroAsset, {})));
    REQUIRE(scene.With<SkeletalMeshComponent>(source.Value(), [&](SkeletalMeshComponent& c) {
        return c.SetSkinnedAsset(mesh) && c.ApplyLoadedSkinnedMesh(mesh_fixture::HeroAsset, loaded);
    }));
    scene.Frame(2);
    CHECK(scene.Follows(ReferenceArm));
}

// 다른 메시를 따라가는(leader pose) 원본은 받아 온 자세를 준다.
TEST(PoseRetargetWorld_FollowsAFollower) {
    WorldScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle follower = scene.AddMesh(scene.AddActor());
    REQUIRE(scene.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(scene.body);
    }));
    REQUIRE(scene.Attach(scene.target, follower));
    scene.MoveSource(Places[0]);
    scene.Frame(2);
    CHECK(scene.Follows(Places[0]));
}

TEST(PoseRetargetWorld_WorksInThePostProcessGraph) {
    WorldScene scene({.isPostProcess = true});
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    scene.Frame();
    for (const Vec3d& place : Places) {
        scene.MoveSource(place);
        CHECK(scene.Follows(place));
    }
}

// 본 하나만 물어도 화면의 자리를 답하고, 노드가 본 시간은 그대로다.
TEST(PoseRetargetWorld_AnswersBoneQueries) {
    WorldScene scene;
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    scene.Frame();
    scene.MoveSource(Places[0]);
    Transform3f at[1] = {Transform3f::Identity()};
    const uint16 bones[] = {ArmBone};
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
        return c.EvaluateAnimationBones(bones, at);
    }));
    CHECK(IsNear(Vec3d(at[0].translation), Places[0] + FollowStep::Shift));
    CHECK(scene.log.deltaSeconds == 0.0);
    scene.Frame();
    CHECK(scene.log.deltaSeconds == FrameSeconds);
}

// 대상이 움직이면 그만큼을 step에 준다. 붙은 채 원본이 움직여도 같다.
TEST(PoseRetargetWorld_GivesTheMotionOfTheTarget) {
    WorldScene scene;
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    scene.Frame(2);
    CHECK(IsNear(scene.log.motion.translation, Vec3d::Zero()));
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.body, [](SkeletalMeshComponent& c) noexcept {
        return c.SetWorldLocationAndRotation(Vec3d(20.0, 0.0, 0.0), Quatd::Identity());
    }));
    scene.Frame();
    CHECK(IsNear(scene.log.motion.translation, Vec3d(-20.0, 0.0, 0.0)));
    scene.Frame();
    CHECK(IsNear(scene.log.motion.translation, Vec3d::Zero()));
}

} // namespace pose_retarget_node_world_tests
