#include "RetargetWorldTestScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <WorldIntegration/Components/AnimationTickPrerequisites.h>

// PoseRetargetComponent가 World의 메시에 주는 값의 시험이다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_component_tests {

using namespace pose_retarget_world_test;

// waits를 모두 기다리게 하는 컴포넌트다.
class CrowdedComponent final : public PoseRetargetComponent {
    ROCKS_NATIVE_TYPE(CrowdedComponent, PoseRetargetComponent, 0x6d1f0c8ae2b94735ull,
                      0x8b47d3e95a106cf2ull)

public:
    explicit CrowdedComponent(Allocator& allocator) noexcept
        : PoseRetargetComponent(allocator), waits(allocator) {
    }

    void ProvideTickPrerequisites(const SkeletalMeshComponent&,
                                  AnimationTickPrerequisites& out) noexcept override {
        for (const ObjectHandle wait : waits) {
            (void)out.Add(wait);
        }
    }

    Array<ObjectHandle> waits;
};

struct CrowdedScene : GivenScene {
    CrowdedScene() noexcept {
        auto registeredType = RegisterNativeClass<CrowdedComponent>(types);
        ready = ready && registeredType && world->DestroyComponent(retarget);
        if (registeredType) {
            token = registeredType.Value();
        }

        const auto added = ready ? world->AddComponent<CrowdedComponent>(OwnerOf(target))
                                 : Result<ObjectHandle>::Failure(ErrorCode::NotReady);
        ready = added.IsOk();
        crowded = added ? added.Value() : ObjectHandle{};
        if (ready) {
            SetSource(crowded, body);
        }
    }

    ~CrowdedScene() {
        CHECK(world->Shutdown());
        world.Reset();
        CHECK(types.Unregister(token));
    }

    TypeRegistrationToken token;
    ObjectHandle crowded;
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

    // 쓰이지 않는 값 때문에 기다리지도 않는다.
    const ObjectHandle unused = scene.AddMesh(scene.AddActor());
    scene.SetSource(later, unused);
    scene.Frame(2);
    CHECK(!scene.WaitsFor(unused) && scene.WaitsFor(scene.body));
    // 먼저 준 것이 없어지면 나중 것이 듣는다.
    REQUIRE(scene.world->DestroyComponent(scene.retarget));
    scene.Frame(2);
    CHECK(scene.WaitsFor(unused) && !scene.WaitsFor(scene.body));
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

// 서로를 따르다 한쪽이 그만두면 남은 쪽은 다시 같은 프레임을 본다.
TEST(PoseRetargetComponent_BrokenLoopsKeepTheOtherOrder) {
    for (const bool breaksFirst : {false, true}) {
        GivenScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle second = scene.AddTarget(GivenMesh);
        const ObjectHandle back = scene.AddRetarget(scene.OwnerOf(second));
        scene.SetSource(scene.retarget, second);
        scene.SetSource(back, scene.target);
        scene.Frame(3);
        const ObjectHandle rest = breaksFirst ? scene.retarget : back;
        const ObjectHandle follower = breaksFirst ? second : scene.target;
        const ObjectHandle leader = breaksFirst ? scene.target : second;
        scene.SetSource(rest, scene.body);
        scene.Frame(2);
        CHECK(scene.Waits(follower, leader));
        for (const Vec3d& place : Places) {
            scene.MoveSource(place);
            CHECK(IsNear(scene.Arm(leader), place + FollowStep::Shift));
            CHECK(IsNear(scene.Arm(follower), place + FollowStep::Shift + FollowStep::Shift));
        }
    }
}

// 한 프레임에 따르는 쪽과 따라가는 쪽을 맞바꾸어도 순서가 따라온다.
TEST(PoseRetargetComponent_TradesPlacesInOneFrame) {
    GivenScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddTarget(GivenMesh);
    const ObjectHandle back = scene.AddRetarget(scene.OwnerOf(second));
    scene.SetSource(scene.retarget, scene.body);
    scene.SetSource(back, scene.target);
    scene.Frame(2);
    CHECK(scene.Waits(second, scene.target));
    for (int turn = 0; turn < 4; ++turn) {
        const bool isBack = turn % 2 == 0;
        const ObjectHandle leader = isBack ? second : scene.target;
        const ObjectHandle follower = isBack ? scene.target : second;
        scene.SetSource(isBack ? back : scene.retarget, scene.body);
        scene.SetSource(isBack ? scene.retarget : back, leader);
        scene.Frame(2);
        CHECK(scene.Waits(follower, leader) && !scene.Waits(leader, follower));
        scene.MoveSource(Places[turn % 3]);
        CHECK(IsNear(scene.Arm(follower), scene.Arm(leader) + FollowStep::Shift));
    }
}

// 원본을 그만두고 그 원본을 대상에 붙이면, 이제 원본이 대상을 기다린다.
TEST(PoseRetargetComponent_SourcesCanBeAttachedToTheTarget) {
    GivenScene scene;
    REQUIRE(scene.ready);
    scene.Frame(2);
    CHECK(scene.WaitsFor(scene.body));
    scene.SetSource(scene.retarget, {});
    REQUIRE(scene.Attach(scene.body, scene.target));
    scene.Frame(2);
    CHECK(scene.Waits(scene.body, scene.target) && !scene.WaitsFor(scene.body));
}

// 사이에 낀 컴포넌트를 떼도 원본이던 메시를 놓아준다. 그 메시를 대상에 붙이면 순서가 뒤집힌다.
TEST(PoseRetargetComponent_DetachingAMiddleComponentLetsGo) {
    GivenScene scene(TargetOptions{});
    REQUIRE(scene.ready);
    scene.SetSource(scene.retarget, {});
    const auto middle = scene.world->AddComponent<SceneComponent>(scene.OwnerOf(scene.target));
    REQUIRE((middle && scene.Attach(middle.Value(), scene.body) &&
             scene.Attach(scene.target, middle.Value())));
    scene.Frame(2);
    CHECK(scene.WaitsFor(scene.body));

    REQUIRE(scene.With<SceneComponent>(middle.Value(),
                                       [](SceneComponent& c) noexcept { return c.Detach(); }));
    REQUIRE(scene.Attach(scene.body, scene.target));
    scene.Frame(2);
    CHECK(!scene.WaitsFor(scene.body) && scene.Waits(scene.body, scene.target));
    CHECK(scene.IsReferencePose());
}

// 너무 많으면 앞의 것만 기다리고 한 번 알린다.
TEST(PoseRetargetComponent_WaitsForTheFirstEight) {
    test::script_world::Logs logs;
    CrowdedScene scene;
    REQUIRE(scene.ready);
    constexpr usize Most = AnimationTickPrerequisites::MaxComponents;
    Array<ObjectHandle> meshes(scene.allocator);
    for (usize index = 0; index < Most + 2; ++index) {
        REQUIRE(meshes.TryPushBack(scene.AddMesh(scene.AddActor())));
    }

    const auto wait = [&](Span<const ObjectHandle> waits) noexcept {
        CHECK(scene.world->With<CrowdedComponent>(scene.crowded, [&](CrowdedComponent& c) noexcept {
            c.waits.Clear();
            CHECK(c.waits.TryAppend(waits));
        }));
        scene.Frame(2);
    };
    const auto before = logs.Warnings();
    wait(meshes.View().Slice(0, Most));
    CHECK(logs.Warnings() == before);
    wait(meshes.View());
    CHECK(logs.Warnings() == before + 1 && logs.Contains("waits for only 8 of the components"));
    for (usize index = 0; index < meshes.Size(); ++index) {
        CHECK(scene.WaitsFor(meshes[index]) == (index < Most));
    }

    // 앞의 것이 빠지면 뒤의 것이 들어온다.
    const auto beforeLast = logs.Warnings();
    wait(meshes.View().Slice(2, Most));
    CHECK(logs.Warnings() == beforeLast);
    for (usize index = 0; index < meshes.Size(); ++index) {
        CHECK(scene.WaitsFor(meshes[index]) == (index >= 2));
    }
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

// 메시가 애니메이션 커브를 쓰지 않아도 본을 물은 답과 화면이 같은 커브를 본다.
TEST(PoseRetargetComponent_BoneQueriesFollowTheCurveSetting) {
    for (const bool isPostProcess : {false, true}) {
        WorldScene scene(
            {.isPostProcess = isPostProcess, .sourceMode = RetargetSourceMode::InputPose});
        REQUIRE(scene.ready);
        REQUIRE(
            scene.With<SkeletalMeshComponent>(scene.target, [](SkeletalMeshComponent& c) noexcept {
                c.SetAllowAnimCurveEvaluation(false);
                return true;
            }));
        scene.Frame(2);
        const usize shown = scene.log.curves.Size();
        scene.log.curves.Clear();
        const uint32 runs = scene.log.runs;
        Transform3f at[1] = {Transform3f::Identity()};
        const uint16 bones[] = {ArmBone};
        REQUIRE(
            scene.With<SkeletalMeshComponent>(scene.target, [&](SkeletalMeshComponent& c) noexcept {
                return c.EvaluateAnimationBones(bones, at);
            }));
        CHECK(scene.log.runs == runs + 1);
        CHECK(scene.log.curves.Size() == shown);
    }
}

// --- 기다릴 컴포넌트의 목록 ---

TEST(AnimationTickPrerequisites_KeepsDistinctComponents) {
    AnimationTickPrerequisites list;
    const auto handle = [](uint32 slot) noexcept {
        ObjectHandle made;
        made.registry = 1;
        made.slot = slot;
        made.generation = 1;
        return made;
    };
    CHECK(list.Add(ObjectHandle{}) && list.Components().IsEmpty());
    for (uint32 slot = 0; slot < AnimationTickPrerequisites::MaxComponents; ++slot) {
        CHECK(list.Add(handle(slot)) && list.Add(handle(slot)));
    }

    CHECK(list.Components().Size() == AnimationTickPrerequisites::MaxComponents);
    CHECK(!list.IsIncomplete());
    // 이미 있는 것과 null은 자리가 없어도 된다.
    CHECK(list.Add(handle(0)) && list.Add(ObjectHandle{}) && !list.IsIncomplete());
    CHECK(!list.Add(handle(AnimationTickPrerequisites::MaxComponents)));
    CHECK(list.IsIncomplete());
    CHECK(list.Components().Size() == AnimationTickPrerequisites::MaxComponents);
}

} // namespace pose_retarget_component_tests
