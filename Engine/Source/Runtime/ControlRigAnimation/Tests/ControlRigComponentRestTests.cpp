#include "../../MotionWarpingWorld/Tests/WarpWarningLog.h"
#include "../Private/ControlRigMoveCheck.h"
#include "ControlRigComponentScene.h"

#include <Base/InitializerList.h>

// 자리가 바뀔 때만 푸는 것이다(Docs/Design/ControlRig 12.5절).
namespace rocks::test {
namespace control_rig_component_rest_tests_file {

using namespace control_rig_component_fixture;
using motion_warping_fixture::WarpWarningLog;

TEST(ControlRigMoveCheck_Thresholds) {
    const detail::ControlRigMoveThresholds usual{0.1, 0.5, 0.01};
    const Transform3d from = Turned(10.0, 20.0, 30.0, 4.0);
    const auto moved = [&](const Transform3d& to,
                           const detail::ControlRigMoveThresholds& thresholds) noexcept {
        return detail::HasMoved(from, to, thresholds);
    };
    Transform3d to = from;
    to.translation.y += 0.09;
    CHECK(!moved(to, usual));
    to.translation.y += 0.02;
    CHECK(moved(to, usual));
    CHECK(!moved(to, {-1.0, 0.5, 0.01}));
    to = from;
    to.scale.z += 0.009;
    CHECK(!moved(to, usual));
    to.scale.z -= 0.02;
    CHECK(moved(to, usual));
    CHECK(!moved(to, {0.1, 0.5, -1.0}));
    for (const double degrees : {0.4, 0.6}) {
        to = from;
        to.rotation = Turned(degrees, 0.0, 0.0).rotation * from.rotation;
        CHECK(moved(to, usual) == (degrees > 0.5));
        // 부호가 반대인 같은 회전이다.
        to.rotation = Quatd(-to.rotation.x, -to.rotation.y, -to.rotation.z, -to.rotation.w);
        CHECK(moved(to, usual) == (degrees > 0.5));
        CHECK(!moved(to, {0.1, -1.0, 0.01}));
    }

    // 0이면 조금만 달라도 움직인 것이다.
    CHECK(!moved(from, {0.0, 0.0, 0.0}));
    to = from;
    to.translation.x += 1.0e-9;
    CHECK(moved(to, {0.0, 0.0, 0.0}));
    to.translation.x = platform::PlatformMath::Infinity<double>();
    CHECK(moved(to, usual));
    to.translation.x -= to.translation.x;
    CHECK(moved(to, usual));
}

// 컨트롤 hook의 자리를 본 arm에 옮긴다. 푼 수를 센다.
struct RestScene : ComponentScene {
    RestScene() noexcept {
        Bone("arm", NoElement, At(0.0, 0.0, 0.0));
        Control("hook", NoElement, RigControlType::Transform);
        CHECK(tables.Variable(Text("size"), tables.Number(1.0), true).Index() == 0);
        On(RigEvent::Forward, 1);
        On(RigEvent::Named, 2, Text("Lift"));
        action = [](ComponentScene& scene, RigExecutionContext& context, int32 step) noexcept {
            auto& self = static_cast<RestScene&>(scene);
            if (step == 1) {
                ++self.solves;
                RigHierarchy& rig = context.Hierarchy();
                CHECK(rig.SetTransform(0, rig.Transform(1, RigSpace::Global), RigSpace::Global));
            }
        };
    }

    bool Start() noexcept {
        if (!ComponentScene::Start()) {
            return false;
        }

        hand = AddPart(actor, "Hand");
        part = AddPart(actor, "Part");
        (void)Link(Input("Hand", RigElementKind::Control, "hook"));
        (void)Link(Output("Part", RigElementKind::Bone, "arm"));
        With([](ControlRigComponent& rig) noexcept { rig.evaluatesOnlyWhenMoved = true; });
        Step(2);
        return true;
    }

    // 한 프레임을 돌리고, 푼 수를 돌려준다.
    int Ran(int frames = 1) noexcept {
        const int before = solves;
        Step(frames);
        return solves - before;
    }

    ObjectHandle hand;
    ObjectHandle part;
    int solves = 0;
};

TEST(ControlRigComponentRest_ComparesWithTheLastSolve) {
    RestScene scene;
    REQUIRE(scene.Start());
    CHECK((scene.solves == 1 && scene.Ran(3) == 0));
    // 프레임마다 문턱의 십분의 일씩 움직여도 열 프레임쯤마다 푼다.
    int solved = 0;
    for (int frame = 1; frame <= 40; ++frame) {
        scene.Put(scene.hand, At(0.01 * frame, 0.0, 0.0));
        solved += scene.Ran();
        const double lag = 0.01 * frame - scene.Place(scene.part).translation.x;
        CHECK((lag >= -1.0e-9 && lag <= 0.1 + 1.0e-9));
    }

    CHECK((solved >= 3 && solved <= 4));
}

TEST(ControlRigComponentRest_OutputsFollowWithoutASolve) {
    RestScene scene;
    REQUIRE(scene.Start());
    scene.Put(scene.hand, At(0.0, 0.0, 30.0));
    CHECK(scene.Ran() == 1);
    // 남이 옮긴 출력을 제자리에 놓는다.
    scene.Put(scene.part, At(9.0, 9.0, 9.0));
    CHECK(scene.Ran() == 0);
    CHECK(NearTransform(scene.Place(scene.part), At(0.0, 0.0, 30.0)));
    CHECK(NearTransform(scene.Element(RigElementKind::Bone, "arm"), At(0.0, 0.0, 30.0)));
    // 쉬는 동안 이어진 출력도 쓴다.
    const ObjectHandle late = scene.AddPart(scene.actor, "Late");
    (void)scene.Link(scene.Output("Later", RigElementKind::Bone, "arm"));
    CHECK((scene.Ran() == 1 && scene.Ran(2) == 0));
    const ObjectHandle later = scene.AddPart(scene.actor, "Later");
    CHECK(scene.Ran() == 0);
    CHECK(NearTransform(scene.Place(later), At(0.0, 0.0, 30.0)));
    CHECK(NearTransform(scene.Place(late), At(0.0, 0.0, 0.0)));
    // 이 컴포넌트가 움직이면 푼다. 문턱 안이면 자리만 맞춘다.
    scene.Put(scene.component, At(0.05, 0.0, 0.0));
    CHECK(scene.Ran() == 0);
    scene.Put(scene.component, At(50.0, 0.0, 0.0));
    CHECK(scene.Ran() == 1);
}

TEST(ControlRigComponentRest_ChangedValuesSolve) {
    RestScene scene;
    REQUIRE(scene.Start());
    const Name hook = scene.Text("hook");
    const RigElementKey arm{RigElementKind::Bone, scene.Text("arm")};
    const auto after = [&](auto change) noexcept {
        scene.With(change);
        const int first = scene.Ran();
        CHECK(scene.Ran(2) == 0);
        return first;
    };
    double size = 3.0;
    const auto setSize = [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetVariable(scene.Text("size"), RigValueView(RigValueType::Float, &size)));
    };
    CHECK(after(setSize) == 1);
    // 같은 값을 다시 주는 것은 바꾸는 것이 아니다.
    CHECK(after(setSize) == 0);
    const auto placeArm = [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetElementTransform(arm, Placed(At(1.0, 2.0, 3.0)), ControlRigSpace::Component));
    };
    CHECK(after(placeArm) == 1);
    CHECK(after([&](ControlRigComponent& rig) noexcept {
              CHECK(rig.Execute(scene.Text("Lift"), 0.0));
          }) == 1);
    CHECK(after([](ControlRigComponent& rig) noexcept { rig.ResetSimulation(); }) == 1);
    CHECK(after([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); }) == 1);
    CHECK(after([](ControlRigComponent& rig) noexcept {
              CHECK(rig.SetEnabled(false));
              CHECK(rig.SetEnabled(true));
          }) == 1);
    CHECK(after([](ControlRigComponent& rig) noexcept { CHECK(rig.RemoveLink(0)); }) == 1);
    // 입력을 뗀 컨트롤은 함수로 옮긴다.
    const RigControlValue value = RigControlValue::FromTransform(
        Vec3d{0.0, 0.0, 8.0}, Rotator<double>{}, Vec3d{1.0, 1.0, 1.0});
    const auto setHook = [&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetControlValue(hook, RigControlType::Transform, value));
    };
    CHECK(after(setHook) == 1);
    CHECK(NearTransform(scene.Place(scene.part), At(0.0, 0.0, 8.0)));
    CHECK(after(setHook) == 0);
}

// 푼 뒤에 본을 고치는 게임도 쉰다. 컨트롤을 고치면 다음에 푼다.
TEST(ControlRigComponentRest_ChangesInsideTheEvents) {
    RestScene scene;
    REQUIRE(scene.Start());
    static RestScene* self = nullptr;
    self = &scene;
    static int movesControl = 0;
    movesControl = 0;
    scene.With([](ControlRigComponent& rig) noexcept {
        CHECK(rig.solveFinished.TryAddLambda([](WeakObjectRef<ControlRigComponent>) noexcept {
            self->With([](ControlRigComponent& component) noexcept {
                CHECK(component.SetElementTransform({RigElementKind::Bone, self->Text("arm")},
                                                    Placed(At(0.0, 7.0, 0.0)),
                                                    ControlRigSpace::Component));
                if (movesControl > 0) {
                    --movesControl;
                    CHECK(component.SetElementTransform(
                        {RigElementKind::Control, self->Text("hook")},
                        Placed(At(0.0, 0.0, 1.0 + movesControl)), ControlRigSpace::Component));
                }
            });
        }));
        CHECK(rig.beforeSolve.TryAddLambda([](WeakObjectRef<ControlRigComponent>) noexcept {
            self->With(
                [](ControlRigComponent& component) noexcept { component.ResetSimulation(); });
        }));
    });
    scene.Put(scene.hand, At(0.0, 0.0, 30.0));
    CHECK((scene.Ran() == 1 && scene.Ran(3) == 0));
    CHECK(NearTransform(scene.Place(scene.part), At(0.0, 7.0, 0.0)));
    movesControl = 2;
    scene.Put(scene.hand, At(0.0, 0.0, 60.0));
    CHECK(scene.Ran(6) == 3);
}

// 쉬지 못하는 rig는 매 프레임 풀고 한 번 알린다.
TEST(ControlRigComponentRest_SomeRigsNeverRest) {
    for (const bool changesByItself : {false, true}) {
        WarpWarningLog log;
        ComponentScene scene;
        const RigOperand count = scene.tables.Variable(scene.Text("count"), scene.tables.Number(0));
        scene.tables.Event(RigEvent::Forward);
        (void)scene.tables.Call("Test.Action", scene.tables.Constant(RigValueType::Int, 1));
        if (changesByItself) {
            scene.tables.Copy(scene.tables.Number(1.0), count);
        }

        (void)scene.tables.Emit(RigOpcode::End);
        static int solves = 0;
        solves = 0;
        scene.action = [](ComponentScene&, RigExecutionContext&, int32) noexcept { ++solves; };
        REQUIRE((log.ready && scene.Start()));
        scene.With([&](ControlRigComponent& rig) noexcept {
            rig.evaluatesOnlyWhenMoved = true;
            rig.resetsToInitial = changesByItself;
        });
        scene.Step(4);
        CHECK(solves == 4);
        CHECK(log.Count("is solved every frame") == 1);
        // 끈 것을 다시 켜면 쉰다.
        scene.With([](ControlRigComponent& rig) noexcept { rig.resetsToInitial = true; });
        scene.Step(4);
        CHECK(solves == (changesByItself ? 8 : 5));
    }
}

} // namespace control_rig_component_rest_tests_file
} // namespace rocks::test
