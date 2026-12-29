#include "RigInstanceTestScene.h"

#include <Base/InitializerList.h>

// 만들기와 정방향의 앞뒤에서 도는 이벤트를 시험한다(Docs/Design/ControlRig 18.7절).
using namespace rocks;
using namespace rocks::rig_test;

namespace control_rig_event_tests_file {

namespace {

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Control = RigElementKind::Control;

constexpr RigEvent Events[] = {RigEvent::Construction, RigEvent::PostConstruction,
                               RigEvent::PreForward, RigEvent::Forward, RigEvent::PostForward};

enum : int32 {
    Making,
    MadeAll,
    Before,
    Moving,
    After
};

// 부른 차례를 숫자로 이어 적는다. Making 다음 MadeAll이면 12다.
void NoteCall(RigInstanceScene& owner, RigExecutionContext&, int32 step) noexcept {
    owner.calls = owner.calls * 10 + step + 1;
}

int32 TakeCalls(RigInstanceScene& scene) noexcept {
    const int32 calls = scene.calls;
    scene.calls = 0;
    return calls;
}

} // namespace

TEST(ControlRigEvents_RunInOrder) {
    RigInstanceScene scene;
    scene.action = &NoteCall;
    // 적은 차례와 상관없다.
    for (int32 step = After; step >= Making; --step) {
        scene.On(Events[step], step);
    }

    scene.Start();
    CHECK(scene.Run().isComplete && TakeCalls(scene) == 12345);
    CHECK(scene.Run().isComplete && TakeCalls(scene) == 345);
    CHECK(scene.Run(RigEvent::Construction).isComplete && TakeCalls(scene) == 12);
    // 역방향과 조작에는 앞뒤가 없다.
    CHECK(scene.Run(RigEvent::Backward).isComplete && TakeCalls(scene) == 0);
}

// 다섯 가운데 어느 것만 있어도 돈다.
TEST(ControlRigEvents_AnySubsetRuns) {
    for (uint32 chosen = 1; chosen < 32; ++chosen) {
        RigInstanceScene scene;
        scene.action = &NoteCall;
        int32 constructing = 0;
        int32 moving = 0;
        for (int32 step = Making; step <= After; ++step) {
            if ((chosen & (1u << step)) != 0) {
                scene.On(Events[step], step);
                int32& expected = step <= MadeAll ? constructing : moving;
                expected = expected * 10 + step + 1;
            }
        }

        scene.Start();
        CHECK(scene.rig.HasEvent(RigEvent::Construction) == (constructing != 0) &&
              scene.rig.HasEvent(RigEvent::Forward) == (moving != 0));
        CHECK(scene.Run(RigEvent::Construction).isComplete && TakeCalls(scene) == constructing);
        CHECK(scene.Run().isComplete && TakeCalls(scene) == moving);
    }
}

TEST(ControlRigEvents_StepsSeeTheSameInput) {
    RigInstanceScene scene;
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        ++owner.calls;
        CHECK(context.Event() == Events[step] && context.WorldSeconds() == 7.0);
        CHECK(context.IsConstructing() == (step <= MadeAll));
        CHECK(context.DeltaSeconds() == (step <= MadeAll ? 0.0 : 0.25));
        // 요소는 만들기의 둘에서만 더한다.
        CHECK((context.Builder() != nullptr) == (step <= MadeAll));
    };
    for (int32 step = Making; step <= After; ++step) {
        scene.On(Events[step], step);
    }

    scene.Start();
    const RigExecuteResult result = scene.Run();
    CHECK(result.isComplete && scene.calls == 5);
    // 셋이 저마다 Builder를 얻지 못했다. 처음 것은 PreForward의 노드다.
    CHECK(result.failureCount == 3 && result.firstFailure.error == RigNodeError::NotAllowed);
    CHECK(result.firstFailure.node == 2);
}

// PostConstruction에서 더한 요소도 만들기에서 더한 것과 같다.
TEST(ControlRigEvents_PostConstructionBuilds) {
    RigInstanceScene scene;
    const uint32 root = scene.Bone("root", NoElement, At(0.0, 0.0, 0.0));
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        if (step == Making) {
            CHECK(context.Builder()->AddBone(owner.Text("hand"), 0, At(1.0, 0.0, 0.0)));
            return;
        }

        const uint32 hand = rig.Find(RigElementKey{Bone, owner.Text("hand")});
        REQUIRE(hand != NoElement);
        RigControlSettings settings;
        settings.type = RigControlType::Float;
        CHECK(context.Builder()->AddControl(owner.Text("grip"), hand, settings));
        // 지금 자세는 만들기가 끝날 때 처음 자세가 된다.
        CHECK(rig.SetTransform(hand, At(8.0, 0.0, 0.0), RigSpace::Local));
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::PostConstruction, MadeAll);
    scene.Start();
    CHECK(scene.Run().isComplete && scene.SetFloat("grip", 5.0));
    const uint32 hand = scene.Find(Bone, "hand");
    REQUIRE(hand != NoElement);
    CHECK(scene.rig.Hierarchy().FirstParent(hand) == root &&
          NearTransform(scene.rig.Hierarchy().Transform(hand, RigSpace::Local), At(1.0, 0.0, 0.0)));
    // 다시 만들어도 여기서 만든 컨트롤의 값을 지킨다.
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.Float("grip") == 5.0);
    CHECK(scene.Find(Control, "grip") != NoElement);
}

// 밖에서 부른 실행 하나가 명령의 한도 하나를 나눠 쓴다.
TEST(ControlRigEvents_ShareTheLimit) {
    RigLogCapture logs;
    logs.Find(0, "event PostForward stopped at the instruction limit");
    logs.Find(1, "event PostConstruction stopped at the instruction limit");
    logs.Find(2, "stopped at the instruction limit");
    RigInstanceScene scene;
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (context.Spend(100)) {
            NoteCall(owner, context, step);
        }
    };
    for (int32 step = Making; step <= After; ++step) {
        scene.On(Events[step], step);
    }

    scene.Start();
    const RigExecuteResult made = scene.Run(RigEvent::Construction);
    CHECK(made.isComplete && made.instructionCount > 200 && TakeCalls(scene) == 12);
    const RigExecuteResult ran = scene.Run();
    CHECK(ran.isComplete && ran.instructionCount > 300 && TakeCalls(scene) == 345);

    RigExecuteInput exact = scene.Input();
    exact.maxInstructions = ran.instructionCount;
    CHECK(scene.rig.Execute(RigEvent::Forward, exact).isComplete && TakeCalls(scene) == 345);
    --exact.maxInstructions;
    CHECK(!scene.rig.Execute(RigEvent::Forward, exact).isComplete && TakeCalls(scene) == 34);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1 && logs.Count(2) == 1);

    // 만들기의 둘째에서 걸려도 rig를 쓰지 못한다.
    RigExecuteInput construction = scene.Input();
    construction.maxInstructions = made.instructionCount - 1;
    CHECK(!scene.rig.Execute(RigEvent::Construction, construction).isComplete);
    CHECK(TakeCalls(scene) == 1 && scene.rig.IsConstructionStopped() &&
          scene.rig.ConstructionSerial() == 0);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(1) == 1 && logs.Count(2) == 2);
    construction.maxInstructions = made.instructionCount;
    CHECK(scene.rig.Execute(RigEvent::Construction, construction).isComplete &&
          TakeCalls(scene) == 12);
}

// 첫 만들기가 메모리를 얻지 못했으면 이어서 돌지 않고 다음에 처음부터 한다.
TEST(ControlRigEvents_FailedConstructionSkipsTheRest) {
    RigInstanceScene scene;
    scene.action = [](RigInstanceScene& owner, RigExecutionContext& context, int32 step) noexcept {
        NoteCall(owner, context, step);
        if (step == owner.mode) {
            context.Fail(RigNodeError::OutOfMemory);
        }
    };
    for (const RigEvent event : {RigEvent::Construction, RigEvent::PostConstruction}) {
        scene.On(event, event == RigEvent::Construction ? Making : MadeAll);
    }

    scene.On(RigEvent::Forward, Moving);
    scene.mode = Making;
    scene.Start();
    CHECK(!scene.Run().isComplete && TakeCalls(scene) == 1);
    scene.mode = MadeAll;
    CHECK(!scene.Run().isComplete && TakeCalls(scene) == 12);
    CHECK(!scene.rig.IsConstructionStopped() && scene.rig.ConstructionSerial() == 0);
    // 정방향은 모자란 노드만 빼고 끝까지 돈다.
    scene.mode = Moving;
    const RigExecuteResult ran = scene.Run();
    CHECK(ran.isComplete && ran.isOutOfMemory && TakeCalls(scene) == 124);
}

} // namespace control_rig_event_tests_file
