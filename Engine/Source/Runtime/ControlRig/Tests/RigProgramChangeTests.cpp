#include "RigTestProgram.h"

#include <Base/InitializerList.h>

// RigProgram::ChangesWithoutInput다(Docs/Design/ControlRig 12.5절).
namespace rocks::rig_test {
namespace {

// Forward와, 그 뒤에 적은 이벤트의 프로그램이다. write는 End 앞까지 적는다.
template <typename Write>
bool Changes(Write write) noexcept {
    RigProgramScene scene;
    RigNodeType clock = ExecutionNode("Test.Clock", CountPins, &ExecuteCount);
    clock.changesOverTime = true;
    CHECK(scene.nodes.Register(clock, ModuleLease()));
    scene.tables.Event(RigEvent::Forward);
    write(scene, scene.tables);
    (void)scene.tables.Emit(RigOpcode::End);
    CHECK(scene.program.Link(scene.tables.View(), scene.nodes, scene.names));
    return scene.program.ChangesWithoutInput();
}

void CallCount(RigTestTables& t, StringView key) noexcept {
    (void)t.Call(key, t.Work(RigValueType::Float), t.Work(RigValueType::Bool));
}

using S = RigProgramScene;
using T = RigTestTables;

} // namespace

TEST(RigProgramChange_PlainProgramsStay) {
    CHECK(!Changes([](S&, T&) noexcept {}));
    // 변수는 읽기만 한다. 배열과 작업에 쓰는 것은 괜찮다.
    CHECK(!Changes([](S& s, T& t) noexcept {
        const RigOperand speed = t.Variable(s.Text("speed"), t.Number(2.0), true);
        const RigOperand sum = t.Work(RigValueType::Float);
        (void)t.Call("Test.Add", speed, t.Number(1.0), sum);
        (void)t.Call("Test.Append", t.Work(RigValueType::Float, true), sum);
        t.Copy(sum, t.Work(RigValueType::Vec3), RigValueComponent::Whole, RigValueComponent::Y);
        const uint32 loop = t.BeginLoop(s.log, t.Work(RigValueType::Int),
                                        t.Work(RigValueType::Float), t.Work(RigValueType::Float));
        t.EndLoop(loop);
    }));
    // 결과를 바꾸지 않는 기억이다.
    CHECK(!Changes([](S&, T& t) noexcept { CallCount(t, "Test.CacheCount"); }));
}

TEST(RigProgramChange_TimeAndState) {
    CHECK(Changes([](S&, T& t) noexcept { CallCount(t, "Test.Clock"); }));
    CHECK(Changes([](S&, T& t) noexcept { CallCount(t, "Test.Count"); }));
}

TEST(RigProgramChange_WritingVariables) {
    CHECK(Changes([](S& s, T&) noexcept { s.Append(1.0); }));
    CHECK(Changes([](S& s, T& t) noexcept {
        t.Copy(t.Number(3.0), t.Variable(s.Text("place"), t.Constant(RigValueType::Vec3, 0, 0, 0)),
               RigValueComponent::Whole, RigValueComponent::Z);
    }));
    CHECK(Changes([](S& s, T& t) noexcept { t.Copy(t.NumberArray(1.0), s.log); }));
    for (int output = 0; output < 3; ++output) {
        CHECK(Changes([&](S& s, T& t) noexcept {
            const RigOperand index = t.Variable(s.Text("index"), t.Constant(RigValueType::Int, 0));
            const RigOperand number = t.Variable(s.Text("number"), t.Number(0.0));
            const RigOperand none;
            t.EndLoop(t.BeginLoop(t.NumberArray(1.0), output == 0 ? index : none,
                                  output == 1 ? number : none, output == 2 ? number : none));
        }));
    }
}

// 게임이 부르는 이벤트와 만들기는 Forward가 부를 때만 센다.
TEST(RigProgramChange_FollowsTheCalledEvents) {
    for (const bool isCalled : {false, true}) {
        CHECK(Changes([&](S& s, T& t) noexcept {
                  if (isCalled) {
                      (void)t.Emit(RigOpcode::CallEvent, 1);
                      (void)t.Emit(RigOpcode::CallEvent, 1);
                  }

                  (void)t.Emit(RigOpcode::End);
                  t.Event(RigEvent::Named, s.Text("outer"));
                  (void)t.Emit(RigOpcode::CallEvent, 2);
                  (void)t.Emit(RigOpcode::End);
                  t.Event(RigEvent::Named, s.Text("inner"));
                  s.Append(1.0);
                  (void)t.Emit(RigOpcode::End);
                  t.Event(RigEvent::Construction);
                  CallCount(t, "Test.Count");
              }) == isCalled);
    }
}

// Forward의 앞뒤에서 도는 이벤트도 매 프레임 돈다. PostConstruction은 만들기다.
TEST(RigProgramChange_EventsAroundForward) {
    for (const RigEvent event :
         {RigEvent::PreForward, RigEvent::PostForward, RigEvent::PostConstruction}) {
        for (const bool hasForward : {false, true}) {
            RigProgramScene scene;
            if (hasForward) {
                scene.tables.Event(RigEvent::Forward);
                (void)scene.tables.Emit(RigOpcode::End);
            }

            scene.tables.Event(event);
            scene.Append(1.0);
            (void)scene.tables.Emit(RigOpcode::End);
            scene.Start();
            CHECK(scene.program.ChangesWithoutInput() == (event != RigEvent::PostConstruction));
        }
    }
}

// Forward가 없는 rig다.
TEST(RigProgramChange_NoForward) {
    RigProgramScene scene;
    scene.tables.Event(RigEvent::Construction);
    scene.Append(1.0);
    (void)scene.tables.Emit(RigOpcode::End);
    scene.Start();
    CHECK(!scene.program.ChangesWithoutInput());
}

} // namespace rocks::rig_test
