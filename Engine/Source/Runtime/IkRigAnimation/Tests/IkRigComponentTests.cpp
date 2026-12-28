#include "IkRigComponentTestScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// 컴포넌트가 준 목표가 메시의 그래프까지 가는지 본다(Docs/Design/IkRig 5.3·5.5절).
namespace ik_rig_component_tests {

using namespace ik_rig_component_test;

constexpr Vec3d Handle(12.0, 5.0, 7.0);
constexpr Vec3d OtherHandle(-3.0, 8.0, 2.0);

TEST(IkRigComponent_KeepsItsGoalsUntilTheyAreCleared) {
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));

    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
    scene.Frame(3);
    CHECK(IsNear(scene.Arm(), Handle));

    // 이름은 대소문자를 가리지 않는다. 같은 이름은 바꾼다.
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("HAND", OtherHandle)));
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("nobody", Handle)));
    CHECK(scene.With<IkRigComponent>(
        rig, [](IkRigComponent& c) noexcept { return c.Goals().Size() == 2; }));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), OtherHandle));

    CHECK(scene.ClearGoal(rig, "hand"));
    CHECK(!scene.ClearGoal(rig, "hand"));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));

    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    CHECK(scene.With<IkRigComponent>(rig, [](IkRigComponent& c) noexcept {
        c.ClearGoals();
        return c.Goals().IsEmpty();
    }));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));
}

TEST(IkRigComponent_RejectsBrokenGoals) {
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    const double NotANumber = platform::PlatformMath::QuietNaN<double>();
    const float Infinite = platform::PlatformMath::Infinity<float>();
    IkGoal broken[5];
    for (IkGoal& goal : broken) {
        goal = scene.GoalAt("hand", OtherHandle);
    }

    broken[0].name = Name{};
    broken[1].position.y = NotANumber;
    broken[2].positionAlpha = Infinite;
    broken[3].rotationAlpha = -Infinite;
    broken[4].rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    for (const IkGoal& goal : broken) {
        CHECK(scene.With<IkRigComponent>(rig, [&](IkRigComponent& c) noexcept {
            return c.SetGoal(goal).Error() == ErrorCode::InvalidArgument && c.Goals().Size() == 1;
        }));
    }

    // 앞의 값이 남는다.
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
}

// 세 공간은 옮기고 돌린 메시에서도 뜻대로다.
TEST(IkRigComponent_PlacesGoalsInTheThreeSpaces) {
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    const Vec3d moved(100.0, 50.0, -20.0);
    const Quatd turned = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.mesh, [&](SkeletalMeshComponent& c) noexcept {
        return c.SetWorldLocationAndRotation(moved, turned);
    }));

    IkGoal goal = scene.GoalAt("hand", Handle);
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), moved + turned.RotateVector(Handle)));

    goal.positionSpace = IkGoalSpace::World;
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));

    goal.positionSpace = IkGoalSpace::Additive;
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), moved + turned.RotateVector(ReferenceArm + Handle)));

    goal.positionSpace = IkGoalSpace::World;
    goal.positionAlpha = 0.5f;
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), (moved + turned.RotateVector(ReferenceArm) + Handle) * 0.5));
}

TEST(IkRigComponent_GivesGoalsToEveryMeshOrToOne) {
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddMesh(scene.actor);
    const ObjectHandle stranger = scene.AddMesh(scene.AddActor());
    const ObjectHandle rig = scene.AddRig(scene.actor);
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
    CHECK(IsNear(scene.Arm(second), Handle));
    CHECK(IsNear(scene.Arm(stranger), ReferenceArm));

    scene.Target(rig, second);
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));
    CHECK(IsNear(scene.Arm(second), Handle));

    // 다른 Actor의 메시에는 주지 않는다.
    scene.Target(rig, stranger);
    scene.Frame();
    CHECK(IsNear(scene.Arm(second), ReferenceArm));
    CHECK(IsNear(scene.Arm(stranger), ReferenceArm));

    // 정한 메시가 없어졌다고 나머지에 주지 않는다.
    scene.Target(rig, second);
    REQUIRE(scene.world->DestroyComponent(second));
    scene.Frame(2);
    CHECK(IsNear(scene.Arm(), ReferenceArm));

    scene.Target(rig, ObjectHandle{});
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
}

TEST(IkRigComponent_AMeshListensToTheFirstOne) {
    test::script_world::Logs logs;
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle second = scene.AddMesh(scene.actor);
    const ObjectHandle first = scene.AddRig(scene.actor);
    const ObjectHandle late = scene.AddRig(scene.actor);
    REQUIRE(scene.SetGoal(first, scene.GoalAt("hand", Handle)));
    REQUIRE(scene.SetGoal(late, scene.GoalAt("hand", OtherHandle)));

    // 메시를 더하면서 난 경고는 세지 않는다.
    const auto before = logs.Warnings();
    // 메시를 나누면 둘 다 쓰인다.
    scene.Target(first, scene.mesh);
    scene.Target(late, second);
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
    CHECK(IsNear(scene.Arm(second), OtherHandle));
    CHECK(logs.Warnings() == before);

    scene.Target(late, ObjectHandle{});
    scene.Frame(3);
    CHECK(IsNear(scene.Arm(), Handle));
    CHECK(IsNear(scene.Arm(second), OtherHandle));
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("another component gives it goals first"));

    REQUIRE(scene.world->DestroyComponent(first));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), OtherHandle));
}

// 물은 본의 자손에 있는 목표가 그 본을 옮겨도 화면과 같은 답이다.
TEST(IkRigComponent_QueriesSolveTheWholePose) {
    for (const bool isPostProcess : {false, true}) {
        ComponentScene scene({.mode = ProbeMode::Lean, .isPostProcess = isPostProcess});
        REQUIRE(scene.ready);
        const ObjectHandle rig = scene.AddRig(scene.actor);
        REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
        scene.Frame();
        CHECK(IsNear(scene.Arm(), Handle));
        CHECK(IsNear(Vec3d(scene.Ask(0)), Handle - ReferenceArm));
        CHECK(IsNear(Vec3d(scene.Ask(ArmBone)), Handle));

        // 본 목록과 목표를 바꿔도 다시 맞다.
        REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", OtherHandle)));
        CHECK(IsNear(Vec3d(scene.Ask(0)), OtherHandle - ReferenceArm));
        CHECK(IsNear(scene.Arm(), Handle));
    }
}

TEST(IkRigComponent_GivesGoalsToThePostProcessGraph) {
    ComponentScene scene({.isPostProcess = true});
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
    CHECK(IsNear(Vec3d(scene.Ask(ArmBone)), Handle));
}

TEST(IkRigComponent_WorksInAnEditorWorld) {
    ComponentScene scene({.kind = WorldKind::Editor});
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    // 편집 World에서는 미리 보기가 애니메이션을 돌린다.
    REQUIRE(scene.With<SkeletalMeshComponent>(scene.mesh, [](SkeletalMeshComponent& c) noexcept {
        return c.AdvanceInEditor(FrameSeconds);
    }));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));
}

// 값을 쓰는 노드가 없는 그래프는 컴포넌트에 묻지 않는다. 물었다면 둘째 컴포넌트가 경고한다.
TEST(IkRigComponent_IsNotAskedByOtherGraphs) {
    test::script_world::Logs logs;
    ComponentScene scene({.hasIkNode = false});
    REQUIRE(scene.ready);
    for (int count = 0; count < 2; ++count) {
        REQUIRE(scene.SetGoal(scene.AddRig(scene.actor), scene.GoalAt("hand", Handle)));
    }

    const auto before = logs.Warnings();
    scene.Frame(2);
    CHECK(IsNear(scene.Arm(), ReferenceArm));
    CHECK(logs.Warnings() == before);
}

// 메시에 없는 sourceBone은 이름마다 한 번 알리고 본은 제자리다.
TEST(IkRigComponent_WarnsAboutMissingSourceBones) {
    test::script_world::Logs logs;
    ComponentScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    IkGoal goal = scene.GoalAt("hand", Handle);
    goal.sourceBone = scene.N("hand_gnu");
    REQUIRE(scene.SetGoal(rig, goal));
    const auto before = logs.Warnings();
    CHECK(IsNear(Vec3d(scene.Ask(ArmBone)), ReferenceArm));
    CHECK(logs.Warnings() == before);
    scene.Frame(3);
    CHECK(IsNear(scene.Arm(), ReferenceArm));
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("hand_gnu"));

    goal.sourceBone = scene.N("hand_gun");
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame(3);
    CHECK(logs.Warnings() == before + 2);

    // 있는 본을 가리키면 바로 따라간다.
    goal.sourceBone = scene.N("root");
    REQUIRE(scene.SetGoal(rig, goal));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Vec3d::Zero()));
    CHECK(logs.Warnings() == before + 2);
}

TEST(IkRigComponent_CanComeAndGoWhilePlaying) {
    ComponentScene scene;
    REQUIRE(scene.ready);
    scene.Frame(2);
    const ObjectHandle rig = scene.AddRig(scene.actor);
    REQUIRE(scene.SetGoal(rig, scene.GoalAt("hand", Handle)));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));

    // 꺼도 목표는 준다(UE와 같다).
    REQUIRE(scene.With<IkRigComponent>(
        rig, [](IkRigComponent& c) noexcept { return c.SetEnabled(false); }));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), Handle));

    REQUIRE(scene.world->DestroyComponent(rig));
    scene.Frame();
    CHECK(IsNear(scene.Arm(), ReferenceArm));
}

} // namespace ik_rig_component_tests
