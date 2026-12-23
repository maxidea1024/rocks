#include "StateTreeScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>
#include <World/ScriptObjectPrepare.h>

// 스크립트 task의 시험이다(Docs/Design/StateTree 13.10절, SR7b): 부르는 순서와 인자, FinishTask,
// 객체의 수명, 부르지 못한 스크립트, 할당 실패.
namespace rocks::test {

namespace state_tree_script_task_tests_file {

namespace {

using namespace gameplay_state_tree_test;

constexpr StringView ProgramText = R"(class Recorder : StateTreeScriptTask {
    var Ticks: int32 = 0;

    override fn ReceiveEnterState(transition: StateTreeScriptTransition) {
        if (transition.ChangeType == StateTreeStateChangeType.Changed) {
            Log.Warning("recorder entered");
        }
    }

    override fn ReceiveTick(deltaSeconds: float32) {
        Ticks = Ticks + 1;
        if (Ticks == 1 && deltaSeconds > 0.01) {
            Log.Warning("recorder ticked");
        }

        if (Ticks == 2) {
            FinishTask(true);
        }
    }

    override fn ReceiveStateCompleted(completionStatus: StateTreeRunStatus) {
        if (completionStatus == StateTreeRunStatus.Succeeded) {
            Log.Warning("recorder completed");
        }
    }

    override fn ReceiveExitState(transition: StateTreeScriptTransition) {
        if (transition.CurrentRunStatus == StateTreeRunStatus.Succeeded) {
            Log.Warning("recorder exited");
        }
    }
}

// 아무것도 재정의하지 않는다.
class Idle : StateTreeScriptTask {
    var Marks: int32 = 0;
    var Copied: int32 = 0;
}

class Quick : StateTreeScriptTask {
    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        FinishTask(true);
    }
}

class Failing : StateTreeScriptTask {
    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        FinishTask(false);
    }
}

// 다음 프레임에 끝낸다. 들어갈 때마다 하나씩 기다린다.
class Later : StateTreeScriptTask {
    var Resumed: int32 = 0;
    var Entered: int32 = 0;

    async fn Work() {
        await NextTick();
        Resumed = Resumed + 1;
        FinishTask(true);
    }

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        Entered = Entered + 1;
        Launch(Work());
    }
}

// 첫 Tick에만 끝낸다. 다시 들어간 뒤에는 앞의 결과가 남지 않아야 한다.
class Brief : StateTreeScriptTask {
    var Entered: int32 = 0;
    var Ticks: int32 = 0;

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        Entered = Entered + 1;
    }

    override fn ReceiveTick(_: float32) {
        Ticks = Ticks + 1;
        if (Ticks == 1) {
            FinishTask(true);
        }
    }
}

// 나가는 동안에도 끝낸다고 한다.
class Clingy : StateTreeScriptTask {
    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        FinishTask(true);
    }

    override fn ReceiveExitState(_: StateTreeScriptTransition) {
        Log.Warning("clingy exited");
        FinishTask(false);
    }
}

// 필드 초기화를 Boom으로 바꿔 객체를 만들지 못한다(ScriptProgram::faulty).
class Unborn : StateTreeScriptTask {
    fn Boom() {
        Log.Info("boom");
        Assert(false, "unborn");
    }
}

class Broken : StateTreeScriptTask {
    override fn ReceiveTick(_: float32) {
        Assert(false, "broken tick");
    }
}
)";

constexpr StringView Names[] = {"Recorder",      "Idle",          "Quick",          "Failing",
                                "Later",         "Broken",        "Recorder.Ticks", "Idle.Marks",
                                "Later.Resumed", "Later.Entered", "Brief",          "Brief.Entered",
                                "Brief.Ticks",   "Clingy",        "Unborn",         "Idle.Copied"};

constexpr ScriptProgram Program{ProgramText, Names, "Unborn"};
// 한 상태가 끝나고 다음 상태로 가기에 넉넉한 Tick 수다.
constexpr int SettleTicks = 3;
// 할당 실패를 옮겨 보는 상한이다.
constexpr uint64 MaxAllocations = 2000;

} // namespace

// 들어가기, tick, 완료, 나가기를 차례로 부르고 인자를 넘긴다. 재정의가 없는 task는 계속 돈다.
TEST(StateTreeScriptTask_RunsOverrides) {
    Logs logs;
    ScriptTaskTree tree(Program, "Recorder");
    ScriptTaskTree idle(Program, "Idle");
    REQUIRE(tree.ready && idle.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(run.exec.ActiveIs("Root.Act"));
    run.Ticks(1);
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Recorder.Ticks", 1));
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Done"));
    const StringView expected[] = {"recorder entered", "recorder ticked", "recorder completed",
                                   "recorder exited"};
    CHECK(LoggedExactly(logs, expected));

    ScriptRun still(idle.Build(), scene);
    REQUIRE(still.Start() == StateTreeRunStatus::Running);
    still.Ticks(SettleTicks);
    CHECK(still.exec.ActiveIs("Root.Act"));
    CHECK(LoggedExactly(logs, expected));
}

// shouldCallTick을 끄면 부르지 않는다.
TEST(StateTreeScriptTask_TickFlag) {
    ScriptTaskTree tree(Program, "Recorder");
    REQUIRE(tree.ready);
    tree.task->shouldCallTick = false;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(SettleTicks);
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Recorder.Ticks", 0));
}

// FinishTask는 부르는 동안이면 그 결과가 되고, 밖이면 task를 끝낸다. 도는 노드가 없으면
// Warning이다.
TEST(StateTreeScriptTask_Finishes) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    struct Case {
        StringView script;
        StringView state;
    };
    for (const Case& entry : {Case{"Quick", "Root.Done"}, Case{"Failing", "Root.Failed"}}) {
        ScriptTaskTree tree(Program, entry.script);
        REQUIRE(tree.ready);
        ScriptRun run(tree.Build(), scene);
        CHECK(run.Start() == StateTreeRunStatus::Running);
        run.Ticks(SettleTicks);
        CHECK(run.exec.ActiveIs(entry.state));
    }

    // 비동기가 끝난 뒤, 그리고 C++에서 바로 끝낸다.
    ScriptTaskTree later(Program, "Later");
    ScriptTaskTree idle(Program, "Idle");
    REQUIRE(later.ready && idle.ready);
    later.task->shouldCallTick = false;
    ScriptRun run(later.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Act"));
    scene.Frames(2);
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Done"));

    ScriptRun outside(idle.Build(), scene);
    REQUIRE(outside.Start() == StateTreeRunStatus::Running);
    CHECK(scene.world->With<StateTreeScriptTask>(
        outside.ObjectOf(idle.task->id),
        [](StateTreeScriptTask& object) noexcept { object.FinishTask(false); }));
    outside.Ticks(1);
    CHECK(outside.exec.ActiveIs("Root.Failed"));
    CHECK(logs.Warnings() == 0);

    auto loose = scene.world->CreateScriptObject(Program.ClassId("Idle"), scene.owner,
                                                 ScriptObjectPrepare{});
    REQUIRE(loose);
    CHECK(scene.world->With<StateTreeScriptTask>(
        loose.Value().Handle(),
        [](StateTreeScriptTask& object) noexcept { object.FinishTask(true); }));
    const StringView expected[] = {"called FinishTask while it is not running"};
    CHECK(LoggedExactly(logs, expected));
    scene.world->DestroyScriptObject(loose.Value().Handle());
}

// 상태에 들어갈 때마다 새 객체이고, 유지 전환은 같은 객체를 쓴다. 나가거나 멈추면 없앤다.
TEST(StateTreeScriptTask_ObjectLifetime) {
    Logs logs;
    ScriptTaskTree tree(Program, "Later");
    REQUIRE(tree.ready && tree.ReenterOnEvent());
    // Done에서 Act로 되돌아간다.
    const ObjectHandle done = tree.Child(tree.root, "Again");
    REQUIRE(!tree.Task(done, "A").IsNull());
    REQUIRE(tree.Go(done, StateTreeTransitionTrigger::OnTick, tree.act));
    REQUIRE(tree.Go(tree.act, StateTreeTransitionTrigger::OnStateSucceeded, done));
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ObjectHandle last;
    {
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        const ObjectHandle first = run.ObjectOf(tree.task->id);
        REQUIRE(!first.IsNull());
        CHECK(scene.OuterOf(first) == scene.owner);

        InstancedStruct<> payload;
        REQUIRE(payload.Emplace<Vec3d>(tree.scene.registry.Types(), tree.scene.env.allocator));
        REQUIRE(run.exec.context.SendEvent({}, Move(payload)));
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.Act"));
        CHECK(run.ObjectOf(tree.task->id) == first);
        CHECK(scene.IntIs(first, "Later.Entered", 2));

        // 나갈 때 앞의 비동기를 취소했으므로 두 번째 것만 끝난다.
        scene.Frames(2);
        CHECK(scene.IntIs(first, "Later.Resumed", 1));

        REQUIRE(run.exec.context.Stop() == StateTreeRunStatus::Stopped);
        scene.Frames(1);
        CHECK(!scene.Alive(first));

        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        last = run.ObjectOf(tree.task->id);
        CHECK(!last.IsNull() && last != first);
    }

    // 도는 채로 없앤 실행이다.
    scene.Frames(1);
    CHECK(!scene.Alive(last));
    CHECK(logs.Warnings() == 0);
}

// 끝난 뒤 유지 전환으로 다시 들어가면 앞의 결과를 쓰지 않고 새로 돈다.
TEST(StateTreeScriptTask_ReentersAfterFinish) {
    Logs logs;
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle act = tree.Child(tree.root, "Act");
    StateTreeScriptTaskNode* const brief = AddScriptTask(tree, act, Program, "Brief");
    auto* const again = tree.Get<StateTreeTransition>(
        tree.Goto(act, StateTreeTransitionTrigger::OnStateSucceeded, act));
    REQUIRE(brief != nullptr && again != nullptr);
    again->reactivateTargetState = StateTreeTransitionChangeTypeRules::ForceSustained;
    // 끝난 상태를 새로 만들지 않고 이어 쓴다.
    tree.scene.Schema(tree.tree)->selectionRules = StateTreeStateSelectionRules::None;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    const ObjectHandle object = run.ObjectOf(brief->id);
    run.Ticks(SettleTicks);
    CHECK(run.exec.ActiveIs("Root.Act"));
    CHECK(run.ObjectOf(brief->id) == object);
    CHECK(scene.IntIs(object, "Brief.Entered", 2));
    CHECK(scene.IntIs(object, "Brief.Ticks", SettleTicks));
    CHECK(logs.Warnings() == 0);
}

// 나가는 동안의 FinishTask는 고른 다음 상태를 바꾸지 않는다.
TEST(StateTreeScriptTask_FinishesWhileExiting) {
    Logs logs;
    ScriptTaskTree tree(Program, "Clingy");
    REQUIRE(tree.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(SettleTicks);
    CHECK(run.exec.ActiveIs("Root.Done"));
    const StringView expected[] = {"clingy exited"};
    CHECK(LoggedExactly(logs, expected));
}

// 부르지 못한 스크립트의 task는 실패하고 한 번 알린다.
TEST(StateTreeScriptTask_CallFailure) {
    Logs logs;
    ScriptTaskTree tree(Program, "Broken");
    REQUIRE(tree.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(SettleTicks);
    CHECK(run.exec.ActiveIs("Root.Failed"));
    CHECK(CountLogs(logs, "script node Subject could not run ReceiveTick") == 1);
}

// 클래스가 없거나 필드 초기화가 실패하면 객체를 만들지 못하고 task가 실패한다.
TEST(StateTreeScriptTask_CreateFailure) {
    Logs logs;
    ScriptTaskTree tree(Program, "Idle");
    REQUIRE(tree.ready);
    tree.task->scriptClass = ClassRef<StateTreeScriptTask>(TypeId{0, 0xbad});
    ScriptTaskTree unborn(Program, "Unborn");
    REQUIRE(unborn.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    uint32 failures = 0;
    for (ScriptTaskTree* const made : {&tree, &unborn}) {
        ScriptRun run(made->Build(), scene);
        CHECK(run.Start() == StateTreeRunStatus::Running);
        CHECK(run.ObjectOf(made->task->id).IsNull());
        run.Ticks(SettleTicks);
        CHECK(run.exec.ActiveIs("Root.Failed"));
        ++failures;
        CHECK(CountLogs(logs, "could not create script node Subject") == failures);
    }
}

// 객체를 만드는 동안의 어느 할당이 실패해도 task가 실패할 뿐이고 객체가 남지 않는다.
TEST(StateTreeScriptNode_AllocationFailure) {
    Logs logs;
    ScriptTaskTree tree(Program, "Idle");
    REQUIRE(tree.ready);
    const IntMember inputs[] = {{"Marks", 4}};
    const IntMember outputs[] = {{"Copied", 0}};
    REQUIRE(MakeIntBag(tree, inputs, tree.task->instance.inputs));
    REQUIRE(MakeIntBag(tree, outputs, tree.task->instance.outputs));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ);
    SystemAllocator system;
    NFailAllocator objects(system);
    ScriptScene scene(Program, &objects);
    REQUIRE(scene.ready);
    bool finished = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAllocations && !finished; ++attempt) {
        ScriptRun run(templ, scene);
        objects.FailOnAttempt(attempt);
        CHECK(run.Start() == StateTreeRunStatus::Running);
        finished = objects.Attempts() < attempt;
        objects.DisableFailure();
        const ObjectHandle object = run.ObjectOf(tree.task->id);
        if (object.IsNull()) {
            ++failures;
            run.Ticks(SettleTicks);
            CHECK(run.exec.ActiveIs("Root.Failed"));
        } else {
            CHECK(scene.IntIs(object, "Idle.Marks", 4));
        }
    }

    CHECK(finished && failures != 0);
}

} // namespace state_tree_script_task_tests_file

} // namespace rocks::test
