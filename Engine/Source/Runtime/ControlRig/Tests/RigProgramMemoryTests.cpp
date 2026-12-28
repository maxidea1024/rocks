#include "RigTestProgram.h"

#include <TestSupport/NFailAllocator.h>

using namespace rocks;
using namespace rocks::rig_test;
using rocks::test::NFailAllocator;

namespace rig_program_memory_tests_file {

namespace {

// 배열, 요소, 상태, 겹친 반복, 속성이 모두 있는 프로그램을 적는다.
void WriteProgram(RigProgramScene& scene, Span<const uint8> properties) noexcept {
    RigTestTables& t = scene.tables;
    const RigOperand list = t.Variable(scene.Text("list"), t.NumberArray(1.0, 2.0, 3.0));
    const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 4));
    const RigOperand sum = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    (void)t.CallNode(t.Node("Test.Sum", RigValueType::Float, properties), sum,
                     t.Work(RigValueType::Name), t.Number(1.0), t.Number(2.0));
    (void)t.Call("Test.Place", t.Element(RigElementKind::Bone, scene.Text("hand")),
                 t.Constant(RigValueType::Vec3, 1, 2, 3));
    const RigOperand copied = t.Work(RigValueType::Float, true);
    t.Copy(list, copied);
    const uint32 outer = t.BeginLoop(copied);
    const uint32 inner = t.BeginLoop(count);
    (void)t.Call("Test.Count", t.Work(RigValueType::Float), t.Work(RigValueType::Bool));
    t.EndLoop(inner);
    t.EndLoop(outer);
    (void)t.Emit(RigOpcode::End);
}

} // namespace

// 프로그램이 등록한 모듈을 붙잡으므로, 노드를 해제해도 프로그램은 돈다.
TEST(RigProgramMemory_ProgramKeepsTheNodeModule) {
    struct Module {
        static void Retain(void* context) noexcept {
            ++static_cast<Module*>(context)->holders;
        }
        static void Release(void* context) noexcept {
            --static_cast<Module*>(context)->holders;
        }

        uint32 holders = 0;
    };

    Module module;
    RigProgramScene scene;
    auto lease = ModuleLease::Acquire(&module, &Module::Retain, &Module::Release);
    REQUIRE(lease);
    const auto id =
        scene.nodes.Register(PureNode("Game.Add", AddPins, &EvaluateAdd), Move(lease.Value()));
    REQUIRE(id);
    CHECK(module.holders == 1);
    {
        RigTestTables& t = scene.tables;
        const RigOperand sum = t.Work(RigValueType::Float);
        t.Event(RigEvent::Forward);
        (void)t.Call("Game.Add", t.Number(2.0), t.Number(3.0), sum);
        scene.Append(sum);
        (void)t.Emit(RigOpcode::End);
        RigProgram program(scene.allocator);
        REQUIRE(program.Link(t.View(), scene.nodes, scene.names));
        CHECK(module.holders == 2);
        REQUIRE(scene.nodes.Unregister(id.Value()));
        CHECK(module.holders == 1);
        REQUIRE(scene.runner.Create(program, scene.hierarchy));
        CHECK(scene.runner.Execute(0, RigExecuteInput()).failureCount == 0);
        CHECK(scene.TakeLog(5.0));
        // 실행기를 비우고 프로그램을 없앤다.
        RigProgramRunner& runner = scene.runner;
        RigProgram empty(scene.allocator);
        REQUIRE(empty.Link(RigProgramTables(), scene.nodes, scene.names));
        REQUIRE(runner.Create(empty, scene.hierarchy));
    }

    CHECK(module.holders == 0);
}

TEST(RigProgramMemory_LinkFailsCleanly) {
    RigProgramScene scene;
    const Array<uint8> properties = scene.SumProperties(2, "wrist");
    WriteProgram(scene, properties.View());
    NFailAllocator failing(scene.allocator);
    uint64 attempt = 1;
    for (;; ++attempt) {
        failing.FailOnAttempt(attempt);
        RigProgram program(failing);
        const auto linked = program.Link(scene.tables.View(), scene.nodes, scene.names);
        CHECK(program.IsLinked() == linked.IsOk());
        if (linked) {
            break;
        }

        CHECK(linked.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(attempt > 10);
}

TEST(RigProgramMemory_CreateFailsCleanly) {
    RigProgramScene scene;
    const Array<uint8> properties = scene.SumProperties(2, "wrist");
    WriteProgram(scene, properties.View());
    (void)scene.Bone("hand", NoElement, At(0.0, 0.0, 0.0));
    REQUIRE(scene.program.Link(scene.tables.View(), scene.nodes, scene.names));
    NFailAllocator failing(scene.allocator);
    RigProgramRunner runner(failing);
    uint64 attempt = 1;
    for (;; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto created = runner.Create(scene.program, scene.hierarchy);
        if (created) {
            break;
        }

        CHECK(created.Error() == ErrorCode::OutOfMemory);
        CHECK(runner.Failures().IsEmpty());
    }

    CHECK(attempt > 5);
    failing.DisableFailure();
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
}

TEST(RigProgramMemory_StopsAllocatingAfterTheFirstRun) {
    RigProgramScene scene;
    const Array<uint8> properties = scene.SumProperties(2, "wrist");
    WriteProgram(scene, properties.View());
    (void)scene.Bone("hand", NoElement, At(0.0, 0.0, 0.0));
    REQUIRE(scene.program.Link(scene.tables.View(), scene.nodes, scene.names));
    NFailAllocator failing(scene.allocator);
    RigProgramRunner runner(failing);
    REQUIRE(runner.Create(scene.program, scene.hierarchy));
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    const uint64 attempts = failing.Attempts();
    for (uint32 run = 0; run < 20; ++run) {
        CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    }

    // 줄었다가 돌아온 배열과 횟수도 할당하지 않는다.
    const RigValueSlot list = runner.Variable(scene.program.FindVariable(scene.Text("list")));
    CHECK(list.Resize(1));
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    REQUIRE(runner.ResetVariables());
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    runner.ResetState();
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    CHECK(failing.Attempts() == attempts);
}

// 돌다가 메모리가 모자라면 그 노드만 실패한다. 다음에 메모리가 있으면 이어서 된다.
TEST(RigProgramMemory_RunsWithoutMemory) {
    RigProgramScene scene;
    const Array<uint8> properties = scene.SumProperties(2, "wrist");
    WriteProgram(scene, properties.View());
    (void)scene.Bone("hand", NoElement, At(0.0, 0.0, 0.0));
    REQUIRE(scene.program.Link(scene.tables.View(), scene.nodes, scene.names));
    NFailAllocator failing(scene.allocator);
    for (uint64 attempt = 1; attempt < 40; ++attempt) {
        failing.DisableFailure();
        RigProgramRunner runner(failing);
        REQUIRE(runner.Create(scene.program, scene.hierarchy));
        failing.FailOnAttempt(attempt);
        const RigExecuteResult result = runner.Execute(0, RigExecuteInput());
        CHECK(result.isComplete);
        CHECK(result.failureCount == 0 || result.firstFailure.error == RigNodeError::OutOfMemory);
        failing.FailFromAttempt(1);
        CHECK(runner.Execute(0, RigExecuteInput()).isComplete);
        failing.DisableFailure();
        CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
        if (result.failureCount == 0) {
            CHECK(attempt > 3);
            return;
        }
    }

    CHECK(false);
}

} // namespace rig_program_memory_tests_file
