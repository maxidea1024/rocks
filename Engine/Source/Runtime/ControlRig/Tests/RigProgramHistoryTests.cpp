#include "RigTestProgram.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 노드가 요소의 수만큼 기억하는 배열을 시험한다(Docs/Design/ControlRig 13.2절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_program_history_tests_file {

namespace {

using Type = RigValueType;

// Test.History 하나를 count와 owner 변수로 부른다. runs가 거짓이면 건너뛴다.
struct HistoryScene : RigProgramScene {
    explicit HistoryScene(StringView key = "Test.History") noexcept {
        const RigOperand runs = tables.Variable(Text("runs"), tables.Constant(Type::Bool, 1));
        const RigOperand count = tables.Variable(Text("count"), tables.Constant(Type::Int, 3));
        const RigOperand owner = tables.Variable(Text("owner"), tables.Constant(Type::Int, 7));
        const RigOperand last = tables.Work(Type::Float);
        const RigOperand steps = tables.Work(Type::Float);
        tables.Event(RigEvent::Forward);
        const uint32 skip = tables.JumpIfFalse(runs);
        (void)tables.Call(key, count, owner, last, steps);
        Append(last);
        Append(steps);
        tables.PatchJump(skip);
        (void)tables.Emit(RigOpcode::End);
        Start();
    }

    // 한 번 돌려 마지막 원소와 State가 센 수를 견준다.
    bool Gives(double last, double steps) noexcept {
        const bool isClean = Run().failureCount == 0;
        return TakeLog(last, steps) && isClean;
    }

    void SetCount(int32 count) noexcept {
        Variable("count").Get<int32>() = count;
    }

    void SetOwner(int32 owner) noexcept {
        Variable("owner").Get<int32>() = owner;
    }
};

constexpr int32 MaxNodeNumbers =
    static_cast<int32>(RigProgramRunner::MaxNodeHistoryBytes / sizeof(double));

} // namespace

TEST(RigProgramHistory_ContinuesWhileTheOwnerAndCountStay) {
    HistoryScene scene;
    CHECK(scene.Gives(1, 1));
    CHECK(scene.Gives(2, 2));
    // 다른 사슬이다. 상태도 함께 처음부터다.
    scene.SetOwner(8);
    CHECK(scene.Gives(1, 1));
    CHECK(scene.Gives(2, 2));
    for (int32 count = 1; count < 40; count += 13) {
        scene.SetCount(count);
        CHECK(scene.Gives(1, 1));
        CHECK(scene.Gives(2, 2));
    }

    scene.SetCount(3);
    CHECK(scene.Gives(1, 1));
    // 아무것도 기억하지 않는 것은 오류가 아니다. 이어지지도 않는다.
    scene.SetCount(0);
    CHECK(scene.Gives(-1, 1));
    CHECK(scene.Gives(-1, 1));
    scene.SetCount(3);
    CHECK(scene.Gives(1, 1));
}

TEST(RigProgramHistory_RestartsWithTheState) {
    for (const bool isKept : {false, true}) {
        HistoryScene scene(isKept ? "Test.KeptHistory" : "Test.History");
        CHECK(scene.Gives(1, 1));
        scene.Variable("runs").Get<bool>() = false;
        (void)scene.Run();
        CHECK(scene.TakeLog());
        scene.Variable("runs").Get<bool>() = true;
        CHECK(isKept ? scene.Gives(2, 2) : scene.Gives(1, 1));
        scene.runner.InterruptState();
        CHECK(isKept ? scene.Gives(3, 3) : scene.Gives(1, 1));
        scene.runner.ResetState();
        CHECK(scene.Gives(1, 1));
        CHECK(scene.Gives(2, 2));
    }
}

// 차례마다 수가 다르고, 한 차례가 늘어도 다른 차례의 것은 그대로다.
TEST(RigProgramHistory_IsSeparateForEachIteration) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand counts = t.Variable(scene.Text("counts"), t.NumberArray(4.0, 2.0, 9.0));
    const RigOperand index = t.Work(Type::Int);
    const RigOperand owner = t.Variable(scene.Text("owner"), t.Constant(Type::Int, 0));
    const RigOperand last = t.Work(Type::Float);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(counts, index);
    (void)t.Call("Test.History", index, owner, last, t.Work(Type::Float));
    scene.Append(last);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(-1, 1, 1));
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(-1, 2, 2));
    // 한 차례를 줄이면 마지막 차례만 건너뛴 것이 된다.
    CHECK(scene.Variable("counts").Resize(2));
    (void)scene.Run();
    CHECK(scene.TakeLog(-1, 3));
    CHECK(scene.Variable("counts").Resize(4));
    (void)scene.Run();
    CHECK(scene.TakeLog(-1, 4, 1, 1));
}

TEST(RigProgramHistory_LimitsANode) {
    for (const StringView key : {StringView("Test.History"), StringView("Test.CacheHistory")}) {
        HistoryScene scene(key);
        scene.SetCount(MaxNodeNumbers);
        CHECK(scene.Gives(1, 1));
        CHECK(scene.Gives(2, 2));
        scene.SetCount(MaxNodeNumbers + 1);
        const RigExecuteResult result = scene.Run();
        CHECK(scene.TakeLog(-1, 1) && result.isComplete);
        if (key == "Test.CacheHistory") {
            CHECK(result.failureCount == 0);
        } else {
            CHECK(result.failureCount == 1 &&
                  result.firstFailure.error == RigNodeError::LimitExceeded);
        }

        scene.SetCount(5);
        CHECK(scene.Gives(1, 1));
    }
}

TEST(RigProgramHistory_LimitsAnInstance) {
    constexpr uint32 NodeCount =
        RigProgramRunner::MaxHistoryBytes / RigProgramRunner::MaxNodeHistoryBytes;
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Constant(Type::Int, MaxNodeNumbers);
    const RigOperand small = t.Variable(scene.Text("small"), t.Constant(Type::Int, 1));
    const RigOperand owner = t.Constant(Type::Int, 1);
    const RigOperand last = t.Work(Type::Float);
    t.Event(RigEvent::Forward);
    for (uint32 node = 0; node < NodeCount; ++node) {
        (void)t.Call("Test.History", count, owner, last, t.Work(Type::Float));
        scene.Append(last);
    }

    (void)t.Call("Test.History", small, owner, last, t.Work(Type::Float));
    scene.Append(last);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    for (uint32 run = 1; run <= 2; ++run) {
        const RigExecuteResult result = scene.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == RigNodeError::LimitExceeded);
        CHECK(scene.TakeLog(run, run, run, run, -1));
    }
}

// 옮긴 실행기의 다음 결과가 원래의 것과 같다. 되풀이해 옮길 때는 할당하지 않는다.
TEST(RigProgramHistory_CopiesWithTheRunner) {
    HistoryScene scene;
    test::NFailAllocator counting(scene.allocator);
    counting.DisableFailure();
    RigProgramRunner copy(counting);
    REQUIRE(copy.Create(scene.program, scene.hierarchy));
    const uint32 event = scene.program.FindEvent(RigEvent::Forward);
    const RigValueSlot log = copy.Variable(scene.log.Index());
    const auto gives = [&](double last, double steps) noexcept {
        log.Clear();
        CHECK(copy.Execute(event, RigExecuteInput()).failureCount == 0);
        const Span<const double> found = log.Values<double>();
        return found.Size() == 2 && found[0] == last && found[1] == steps;
    };

    CHECK(scene.Gives(1, 1));
    CHECK(scene.Gives(2, 2));
    REQUIRE(copy.CopyFrom(scene.runner));
    CHECK(gives(3, 3));
    CHECK(gives(4, 4));
    CHECK(scene.Gives(3, 3));
    const usize attempts = counting.Attempts();
    REQUIRE(copy.CopyFrom(scene.runner));
    CHECK(gives(4, 4));
    CHECK(counting.Attempts() == attempts);

    // 원래의 것이 처음부터면 옮긴 것도 그렇다. 앞서 옮긴 것이 남지 않는다.
    scene.runner.ResetState();
    REQUIRE(copy.CopyFrom(scene.runner));
    CHECK(gives(1, 1));
    HistoryScene other;
    REQUIRE(other.runner.Create(scene.program, scene.hierarchy));
    REQUIRE(copy.CopyFrom(other.runner));
    CHECK(gives(1, 1));

    // 한도를 세는 크기도 옮긴다. 되풀이해 옮겨도 쌓이지 않는다.
    scene.SetCount(MaxNodeNumbers);
    CHECK(scene.Gives(1, 1));
    for (uint32 round = 0; round < 6; ++round) {
        REQUIRE(copy.CopyFrom(scene.runner));
        CHECK(gives(2, 2));
    }
}

TEST(RigProgramHistory_RecoversWhenMemoryRunsOut) {
    for (const StringView key : {StringView("Test.History"), StringView("Test.CacheHistory")}) {
        const bool isCache = key == "Test.CacheHistory";
        HistoryScene scene(key);
        test::NFailAllocator failing(scene.allocator);
        failing.DisableFailure();
        RigProgramRunner runner(failing);
        REQUIRE(runner.Create(scene.program, scene.hierarchy));
        const uint32 event = scene.program.FindEvent(RigEvent::Forward);
        const RigValueSlot log = runner.Variable(scene.log.Index());
        CHECK(log.Resize(16));
        const auto run = [&]() noexcept {
            log.Clear();
            return runner.Execute(event, RigExecuteInput());
        };
        const auto wrote = [&](double last, double steps) noexcept {
            const Span<const double> found = log.Values<double>();
            return found.Size() == 2 && found[0] == last && found[1] == steps;
        };

        CHECK(run().failureCount == 0 && wrote(1, 1));
        runner.Variable(scene.program.FindVariable(scene.Text("count"))).Get<int32>() = 1000;
        failing.FailFromAttempt(1);
        const RigExecuteResult result = run();
        failing.DisableFailure();
        CHECK(result.isComplete && wrote(-1, 1));
        CHECK(isCache ? result.failureCount == 0
                      : result.failureCount == 1 &&
                            result.firstFailure.error == RigNodeError::OutOfMemory);
        CHECK(run().failureCount == 0 && wrote(1, 1));
        CHECK(run().failureCount == 0 && wrote(2, 2));
    }
}

} // namespace rig_program_history_tests_file
