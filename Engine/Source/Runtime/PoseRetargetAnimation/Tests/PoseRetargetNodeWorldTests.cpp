#include "RetargetWorldTestScene.h"

#include <Base/InitializerList.h>

// World에서 다른 메시에 붙은 메시가 그 자세를 옮겨 받는지 본다(Docs/Design/PoseRetarget 5.3·5.6절).
namespace pose_retarget_node_world_tests {

using namespace pose_retarget_world_test;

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

// 부착 관계를 뒤집어도 자식이 부모를 기다린다. 앞의 순서가 남으면 새 순서와 순환한다.
TEST(PoseRetargetWorld_ReversedAttachmentsKeepTheOrder) {
    test::script_world::Logs logs;
    WorldScene scene;
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    scene.Frame(2);
    const auto before = logs.Warnings();
    REQUIRE(scene.With<SceneComponent>(
        scene.target, [](SceneComponent& c) noexcept { return c.Detach().IsOk(); }));
    REQUIRE(scene.Attach(scene.body, scene.target));
    scene.Frame();
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("not attached to a skeletal mesh"));
    // 부착의 순서와 같은 방향이라 순환하지 않는다.
    CHECK(scene.world->AddTickPrerequisite({scene.body}, {scene.target}));
}

// 자세를 읽는 그래프를 멈추면 부모를 기다리지 않는다.
TEST(PoseRetargetWorld_StoppedGraphsWaitForNothing) {
    WorldScene scene;
    REQUIRE((scene.ready && scene.Attach(scene.target, scene.body)));
    scene.Frame(2);
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationGraph(SoftObjectRef<AnimationGraph>(scene.allocator));
    }));
    scene.Frame();
    REQUIRE(scene.With<SceneComponent>(
        scene.target, [](SceneComponent& c) noexcept { return c.Detach().IsOk(); }));
    CHECK(scene.world->AddTickPrerequisite({scene.body}, {scene.target}));
}

} // namespace pose_retarget_node_world_tests
