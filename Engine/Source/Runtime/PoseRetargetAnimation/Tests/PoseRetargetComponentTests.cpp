#include "RetargetWorldTestScene.h"

#include <AnimationGraph/AnimationNodeInputs.h>
#include <PoseRetargetAnimation/PoseRetargetInput.h>

// PoseRetargetComponent가 World의 메시에 주는 값의 시험이다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_component_tests {

using namespace pose_retarget_world_test;

constexpr TargetOptions GivenMesh{.sourceMode = RetargetSourceMode::GivenMesh};

// 대상의 Actor에 원본을 주는 컴포넌트가 있는 장면이다. 두 메시는 붙어 있지 않다.
struct GivenScene : WorldScene {
    explicit GivenScene(const TargetOptions& chosen = GivenMesh) noexcept : WorldScene(chosen) {
        retarget = ready ? AddRetarget(OwnerOf(target)) : ObjectHandle{};
        ready = ready && !retarget.IsNull();
        if (ready) {
            SetSource(retarget, body);
        }
    }

    bool Gives(ObjectHandle component, ObjectHandle mesh) noexcept {
        bool gives = false;
        CHECK(world->With<SkeletalMeshComponent>(
            mesh, [&](const SkeletalMeshComponent& toMesh) noexcept {
                Change(component, [&](PoseRetargetComponent& c) noexcept {
                    AnimationNodeInputs inputs;
                    c.ProvideAnimationInputs(toMesh, inputs);
                    gives = inputs.Find<PoseRetargetInput>() != nullptr;
                });
            }));
        return gives;
    }

    void Move(ObjectHandle mesh, const Vec3d& place) noexcept {
        CHECK(With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetWorldLocationAndRotation(place, Quatd::Identity());
        }));
    }

    // 대상이 mesh의 Tick을 기다리는지다. 기다리면 거꾸로는 걸 수 없다.
    bool WaitsFor(ObjectHandle mesh) noexcept {
        if (!world->AddTickPrerequisite({mesh}, {target})) {
            return true;
        }

        CHECK(world->RemoveTickPrerequisite({mesh}, {target}));
        return false;
    }

    ObjectHandle retarget;
};

// --- 메시 ---

TEST(PoseRetargetComponent_FollowsAnotherActorInTheSameFrame) {
    GivenScene scene;
    REQUIRE(scene.ready);
    scene.Frame();
    for (const Vec3d& place : Places) {
        scene.MoveSource(place);
        CHECK(scene.Follows(place));
    }

    CHECK(scene.log.binds == 1);
}

TEST(PoseRetargetComponent_ChangesTheSource) {
    test::script_world::Logs logs;
    GivenScene scene;
    REQUIRE(scene.ready);
    scene.Frame();
    scene.MoveSource(Places[0]);
    CHECK(scene.WaitsFor(scene.body));
    const ObjectHandle other = scene.AddMesh(scene.AddActor());
    const ObjectHandle otherRig = scene.AddRig(scene.OwnerOf(other));
    REQUIRE(scene.SetGoal(otherRig, scene.GoalAt("hand", Places[1])));
    scene.SetSource(scene.retarget, other);
    scene.Frame(2);
    CHECK(scene.Follows(Places[1]));
    CHECK(!scene.WaitsFor(scene.body) && scene.WaitsFor(other));

    // 원본이 없어지면 기준 자세다. 까닭은 한 번 알린다.
    const auto before = logs.Warnings();
    REQUIRE(scene.world->DestroyActor(scene.OwnerOf(other)));
    scene.Frame(3);
    CHECK(scene.IsReferencePose());
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("no component gives it a source mesh"));

    scene.SetSource(scene.retarget, scene.body);
    scene.Frame(2);
    CHECK(scene.Follows(Places[0]));
    scene.SetSource(scene.retarget, {});
    scene.Frame(2);
    CHECK(scene.IsReferencePose() && !scene.WaitsFor(scene.body));
    CHECK(logs.Warnings() == before + 1);
}

// 원본인 메시와 고르지 않은 메시에는 주지 않는다.
TEST(PoseRetargetComponent_GivesToTheChosenMeshes) {
    GivenScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Gives(scene.retarget, scene.target));
    CHECK(!scene.Gives(scene.retarget, scene.body));
    const ObjectHandle second = scene.AddMesh(scene.OwnerOf(scene.target));
    CHECK(scene.Gives(scene.retarget, second));
    const auto choose = [&](ObjectHandle mesh) noexcept {
        scene.Change(scene.retarget, [&](PoseRetargetComponent& c) noexcept {
            c.SetTargetMesh(WeakObjectRef<SkeletalMeshComponent>(mesh));
        });
    };
    choose(second);
    CHECK(scene.Gives(scene.retarget, second) && !scene.Gives(scene.retarget, scene.target));
    scene.MoveSource(Places[0]);
    CHECK(scene.IsReferencePose());
    choose(scene.target);
    scene.Frame(2);
    CHECK(scene.Follows(Places[0]));

    // 고른 메시가 없어지면 아무에게도 주지 않는다.
    choose(second);
    REQUIRE(scene.world->DestroyComponent(second));
    scene.Frame(2);
    CHECK(!scene.Gives(scene.retarget, scene.target));
}

TEST(PoseRetargetComponent_TheFirstComponentWins) {
    test::script_world::Logs logs;
    GivenScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle later = scene.AddRetarget(scene.OwnerOf(scene.target));
    scene.SetSource(later, scene.AddMesh(scene.AddActor()));
    const auto before = logs.Warnings();
    scene.Frame();
    scene.MoveSource(Places[0]);
    scene.Frame(3);
    CHECK(scene.Follows(Places[0]));
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("another component gives it values first"));
}

// 메시가 여럿을 따라가도 순환하지 않으면 모두 같은 프레임이다.
TEST(PoseRetargetComponent_FollowsAFollowerOfTheSource) {
    GivenScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle follower = scene.AddMesh(scene.AddActor());
    REQUIRE(scene.With<SkeletalMeshComponent>(follower, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetLeaderPoseComponent(scene.body);
    }));
    scene.SetSource(scene.retarget, follower);
    scene.Frame(2);
    for (const Vec3d& place : Places) {
        scene.MoveSource(place);
        CHECK(scene.Follows(place));
    }
}

// 서로를 따르면 한쪽은 한 프레임 늦고, World가 한 번 알린다. 끝없이 기다리지 않는다.
TEST(PoseRetargetComponent_SourcesMayFollowEachOther) {
    test::script_world::Logs logs;
    GivenScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddTarget(GivenMesh);
    const ObjectHandle back = scene.AddRetarget(scene.OwnerOf(second));
    scene.SetSource(scene.retarget, second);
    scene.SetSource(back, scene.target);
    const auto before = logs.Warnings();
    scene.Frame(6);
    CHECK(logs.Warnings() == before + 1);
}

// 그래프를 멈추면 원본을 기다리지 않는다.
TEST(PoseRetargetComponent_StoppedGraphsWaitForNothing) {
    GivenScene scene;
    REQUIRE(scene.ready);
    scene.Frame(2);
    CHECK(scene.WaitsFor(scene.body));
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetAnimationGraph(SoftObjectRef<AnimationGraph>(scene.allocator));
    }));
    scene.Frame(2);
    CHECK(!scene.WaitsFor(scene.body));
}

// --- 값 ---

TEST(PoseRetargetComponent_GivesGameValues) {
    GivenScene scene;
    REQUIRE(scene.ready);
    const Name speed = scene.N("Speed");
    const Name aim = scene.N("Aim");
    scene.Change(scene.retarget, [&](PoseRetargetComponent& c) noexcept {
        CHECK(c.SetGameValue(RetargetGameValue::Number(speed, 1.0)));
        CHECK(c.SetGameValue(RetargetGameValue::Vector(aim, Vec3d(1.0, 2.0, 3.0))));
        // 이름이 같으면 바꾼다.
        CHECK(c.SetGameValue(RetargetGameValue::Number(speed, 2.0)));
        CHECK(c.GameValues().Size() == 2);
        const auto unnamed = c.SetGameValue(RetargetGameValue::Number(Name{}, 1.0));
        CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
        const auto broken = c.SetGameValue(
            RetargetGameValue::Number(speed, platform::PlatformMath::QuietNaN<double>()));
        CHECK(!broken && broken.Error() == ErrorCode::InvalidArgument);
    });
    scene.Frame(2);
    REQUIRE((scene.log.Value(speed) != nullptr && scene.log.Value(aim) != nullptr));
    CHECK(scene.log.Value(speed)->components[0] == 2.0);

    scene.Change(scene.retarget, [&](PoseRetargetComponent& c) noexcept {
        CHECK(c.ClearGameValue(speed) && !c.ClearGameValue(speed));
    });
    scene.Frame();
    CHECK(scene.log.Value(speed) == nullptr && scene.log.Value(aim) != nullptr);
    scene.Change(scene.retarget, [](PoseRetargetComponent& c) noexcept { c.ClearGameValues(); });
    scene.Frame();
    CHECK(scene.log.values.IsEmpty());
}

// 발판과 함께 움직이면 발판에 대해서는 멈춘 것이다. 발판의 이번 자리를 보려고 그 Tick을 기다린다.
TEST(PoseRetargetComponent_RidesTheGround) {
    GivenScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle lift = scene.AddMesh(scene.AddActor());
    const auto ride = [&](ObjectHandle ground) noexcept {
        scene.Change(scene.retarget, [&](PoseRetargetComponent& c) noexcept {
            c.SetGround(WeakObjectRef<SceneComponent>(ground));
        });
    };
    ride(lift);
    scene.Frame(2);
    CHECK(scene.WaitsFor(lift));
    scene.Move(lift, Vec3d(0.0, 0.0, 30.0));
    scene.Move(scene.target, Vec3d(0.0, 0.0, 30.0));
    scene.Frame();
    CHECK(IsNear(scene.log.motion.translation, Vec3d::Zero()));
    scene.Move(lift, Vec3d(0.0, 0.0, 50.0));
    scene.Frame();
    CHECK(IsNear(scene.log.motion.translation, Vec3d(0.0, 0.0, 20.0)));

    // 발판이 없어지면 땅에 대해서다.
    REQUIRE(scene.world->DestroyActor(scene.OwnerOf(lift)));
    scene.Frame(2);
    scene.Move(scene.target, Vec3d(5.0, 0.0, 30.0));
    scene.Frame();
    CHECK(IsNear(scene.log.motion.translation, Vec3d(-5.0, 0.0, 0.0)));
}

// --- 본을 물을 때 ---

// 본 하나를 물어도 step은 커브를 보고 답한다.
TEST(PoseRetargetComponent_BoneQueriesSeeTheCurves) {
    for (const bool isPostProcess : {false, true}) {
        WorldScene scene(
            {.isPostProcess = isPostProcess, .sourceMode = RetargetSourceMode::InputPose});
        REQUIRE(scene.ready);
        scene.Frame(2);
        REQUIRE(scene.log.curves.Size() == 1);
        scene.log.curves.Clear();
        const uint32 runs = scene.log.runs;
        Transform3f at[1] = {Transform3f::Identity()};
        const uint16 bones[] = {ArmBone};
        REQUIRE(
            scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
                return c.EvaluateAnimationBones(bones, at);
            }));
        CHECK(scene.log.runs == runs + 1 && scene.log.deltaSeconds == 0.0);
        REQUIRE(scene.log.curves.Size() == 1);
        CHECK(scene.log.curves[0].name == scene.N("Smile"));
        CHECK(scene.log.curves[0].value == WorldScene::SmileValue);
    }
}

} // namespace pose_retarget_component_tests
