#include "RigTestProgram.h"

#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;

namespace rig_program_state_tests_file {

namespace {

// Test.Count를 부르고 결과를 적는다.
void AppendCount(RigProgramScene& scene, StringView key = "Test.Count") noexcept {
    const RigOperand count = scene.tables.Work(RigValueType::Float);
    (void)scene.tables.Call(key, count, scene.tables.Work(RigValueType::Bool));
    scene.Append(count);
}

} // namespace

TEST(RigProgramState_KeepsStateWhileANodeRuns) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand runs = t.Variable(scene.Text("runs"), t.Constant(RigValueType::Bool, 1));
    t.Event(RigEvent::Forward);
    const uint32 skip = t.JumpIfFalse(runs);
    AppendCount(scene);
    t.PatchJump(skip);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Backward);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    // 다른 이벤트가 사이에 돌아도 이어진다.
    (void)scene.Run(RigEvent::Backward);
    (void)scene.Run();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 2.0, 3.0));
    // 한 번 건너뛰면 처음부터다.
    scene.Variable("runs").Get<bool>() = false;
    (void)scene.Run();
    scene.Variable("runs").Get<bool>() = true;
    (void)scene.Run();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 2.0));
    scene.runner.ResetState();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0));
    // 앞에서 멈춘 실행도 건너뛴 것이다.
    CHECK(!scene.Run(RigEvent::Forward, 0).isComplete);
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0));
}

TEST(RigProgramState_IsSeparateForEachIteration) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 2));
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(count);
    AppendCount(scene);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 1.0, 2.0, 2.0));
    scene.Variable("count").Get<int32>() = 3;
    (void)scene.Run();
    CHECK(scene.TakeLog(3.0, 3.0, 1.0));
    scene.Variable("count").Get<int32>() = 1;
    (void)scene.Run();
    scene.Variable("count").Get<int32>() = 3;
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0, 5.0, 1.0, 1.0));
}

// 겹친 반복은 (바깥 차례, 안쪽 차례)마다 상태가 하나다. 안쪽의 횟수가 바뀌어도 섞이지 않는다.
TEST(RigProgramState_FollowsThePairOfIterations) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand counts = t.Variable(scene.Text("counts"), t.NumberArray(1.0, 2.0));
    const RigOperand limit = t.Work(RigValueType::Float);
    const RigOperand index = t.Work(RigValueType::Int);
    const RigOperand number = t.Work(RigValueType::Float);
    const RigOperand isInside = t.Work(RigValueType::Bool);
    t.Event(RigEvent::Forward);
    const uint32 outerLoop = t.BeginLoop(counts, RigOperand(), RigOperand(), limit);
    const uint32 innerLoop = t.BeginLoop(t.Constant(RigValueType::Int, 5), index);
    t.Copy(index, number);
    (void)t.Call("Test.Less", number, limit, isInside);
    const uint32 toCount = t.JumpIfFalse(isInside);
    AppendCount(scene);
    const uint32 toEnd = t.Emit(RigOpcode::Jump);
    t.PatchJump(toCount);
    (void)t.Emit(RigOpcode::LoopExit);
    t.PatchJump(toEnd);
    t.EndLoop(innerLoop);
    t.EndLoop(outerLoop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 1.0, 1.0));
    (void)scene.Run();
    CHECK(scene.TakeLog(2.0, 2.0, 2.0));
    // 첫 바깥 차례의 횟수를 늘려도 둘째 바깥 차례의 상태는 그대로다.
    scene.Variable("counts").Values<double>()[0] = 3.0;
    (void)scene.Run();
    CHECK(scene.TakeLog(3.0, 1.0, 1.0, 3.0, 3.0));
    scene.Variable("counts").Values<double>()[0] = 0.0;
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0, 4.0));
    scene.runner.ResetState();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 1.0));
}

// 부를 때마다 불린 이벤트의 상태가 한 번씩 나아간다. 부른 쪽의 차례와는 무관하다.
TEST(RigProgramState_AdvancesOnEachEventCall) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Named, scene.Text("step"));
    AppendCount(scene);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 2));
    (void)t.Emit(RigOpcode::CallEvent, 0);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 2.0, 3.0, 4.0));
}

// 한도로 멈춘 실행에서 닿은 차례의 상태는 이어지고, 닿지 못한 차례는 다음에 처음부터다.
TEST(RigProgramState_RestartsTheIterationsNotReached) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 4));
    (void)t.Call("Test.Count", count, t.Work(RigValueType::Bool));
    scene.Append(count);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().isComplete);
    CHECK(scene.TakeLog(1, 1, 1, 1));
    // 이벤트의 명령 다섯과 차례마다 셋이다. 두 차례만 돈다.
    CHECK(!scene.Run(RigEvent::Forward, 11).isComplete);
    CHECK(scene.TakeLog(2, 2));
    CHECK(scene.Run().isComplete);
    CHECK(scene.TakeLog(3, 3, 1, 1));
}

TEST(RigProgramState_LimitsStates) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand outer = t.Variable(scene.Text("outer"), t.Constant(RigValueType::Int, 1));
    const RigOperand inner = t.Variable(
        scene.Text("inner"), t.Constant(RigValueType::Int, RigProgramRunner::MaxStatesPerNode));
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(inner);
    (void)t.Call("Test.Count", t.Work(RigValueType::Float), t.Work(RigValueType::Bool));
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Backward);
    const uint32 outerLoop = t.BeginLoop(outer);
    const uint32 innerLoop = t.BeginLoop(inner);
    (void)t.Call("Test.Count", t.Work(RigValueType::Float), t.Work(RigValueType::Bool));
    t.EndLoop(innerLoop);
    t.EndLoop(outerLoop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    const RigEvent events[] = {RigEvent::Forward, RigEvent::Backward};
    for (const RigEvent event : events) {
        scene.Variable("inner").Get<int32>() = RigProgramRunner::MaxStatesPerNode;
        CHECK(scene.Run(event).failureCount == 0);
        scene.Variable("inner").Get<int32>() = RigProgramRunner::MaxStatesPerNode + 2;
        const RigExecuteResult result = scene.Run(event);
        CHECK(result.isComplete && result.failureCount == 2 &&
              result.firstFailure.error == RigNodeError::LimitExceeded);
    }
}

// Kept와 Cache는 노드를 건너뛰어도 이어지고, ResetState가 처음으로 돌린다.
TEST(RigProgramState_KeptAndCachedStatesSurviveSkippedRuns) {
    const StringView keys[] = {"Test.KeptCount", "Test.CacheCount"};
    for (const StringView key : keys) {
        RigProgramScene scene;
        RigTestTables& t = scene.tables;
        const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 2));
        t.Event(RigEvent::Forward);
        const uint32 loop = t.BeginLoop(count);
        AppendCount(scene, key);
        t.EndLoop(loop);
        (void)t.Emit(RigOpcode::End);
        scene.Start();
        (void)scene.Run();
        (void)scene.Run();
        CHECK(scene.TakeLog(1, 1, 2, 2));
        scene.Variable("count").Get<int32>() = 1;
        (void)scene.Run();
        scene.Variable("count").Get<int32>() = 0;
        (void)scene.Run();
        scene.Variable("count").Get<int32>() = 3;
        (void)scene.Run();
        CHECK(scene.TakeLog(3, 4, 3, 1));
        scene.runner.ResetState();
        (void)scene.Run();
        CHECK(scene.TakeLog(1, 1, 1));
        (void)scene.Run();
        CHECK(scene.TakeLog(2, 2, 2));
    }
}

// 기억은 얻지 못해도 오류가 아니다. 상태는 오류다.
TEST(RigProgramState_CachesWorkWithoutMemory) {
    const StringView keys[] = {"Test.KeptCount", "Test.CacheCount"};
    for (const StringView key : keys) {
        const bool isCache = key == "Test.CacheCount";
        RigProgramScene scene;
        RigTestTables& t = scene.tables;
        test::NFailAllocator failing(scene.allocator);
        const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 1));
        t.Event(RigEvent::Forward);
        const uint32 loop = t.BeginLoop(count);
        AppendCount(scene, key);
        t.EndLoop(loop);
        (void)t.Emit(RigOpcode::End);
        REQUIRE(scene.program.Link(t.View(), scene.nodes, scene.names));
        RigProgramRunner runner(failing);
        failing.DisableFailure();
        REQUIRE(runner.Create(scene.program, scene.hierarchy));
        const RigValueSlot log = runner.Variable(scene.log.Index());
        CHECK(log.Resize(64));
        log.Clear();
        const uint32 event = scene.program.FindEvent(RigEvent::Forward);
        CHECK(runner.Execute(event, RigExecuteInput()).failureCount == 0);
        const auto written = [&log](uint32 index) noexcept { return log.Values<double>()[index]; };
        runner.Variable(scene.program.FindVariable(scene.Text("count"))).Get<int32>() = 40;
        log.Clear();
        failing.FailFromAttempt(1);
        const RigExecuteResult result = runner.Execute(event, RigExecuteInput());
        failing.DisableFailure();
        CHECK(result.isComplete && (result.failureCount == 0) == isCache);
        REQUIRE(log.AsArray().Count() == 40);
        CHECK(written(0) == 2.0 && written(39) == (isCache ? -1.0 : 0.0));
        log.Clear();
        CHECK(runner.Execute(event, RigExecuteInput()).failureCount == 0);
        CHECK(written(0) == 3.0 && written(39) == 1.0);
    }
}

// 상태의 수가 한도를 넘은 차례에서 기억은 없는 것과 같다.
TEST(RigProgramState_CachesPastTheLimitAreEmpty) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand last = t.Variable(scene.Text("last"), t.Number(0.0));
    t.Event(RigEvent::Forward);
    const uint32 loop =
        t.BeginLoop(t.Constant(RigValueType::Int, RigProgramRunner::MaxStatesPerNode + 1));
    (void)t.Call("Test.CacheCount", last, t.Work(RigValueType::Bool));
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Variable("last").Get<double>() == -1.0);
}

} // namespace rig_program_state_tests_file
