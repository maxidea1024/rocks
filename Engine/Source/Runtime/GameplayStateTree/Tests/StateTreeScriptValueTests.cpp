#include "StateTreeScriptTestSupport.h"

#include <Base/InitializerList.h>

// 스크립트 task의 값 묶음 시험이다(Docs/Design/StateTree 13.4·13.7·13.10절, SR7b): 들어가고 나가는
// 값, 맞지 않는 멤버, 다시 적용한 스크립트, 컴파일 오류.
namespace rocks::test {

namespace state_tree_script_value_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using NodeData = StateTreeScriptTaskInstanceData;
using state_tree_fixture::TestTaskInstanceData;

constexpr StringView ProgramText = R"(class Mover : StateTreeScriptTask {
    var Speed: int32 = 1;
    var Label: int32 = 2;
    var AtEnter: int32 = 0;
    var Total: int32 = 0;
    var Word: string = "";

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        AtEnter = Speed;
        Label = Label + 1;
        Total = Speed * 10;
    }

    override fn ReceiveTick(_: float32) {
        Total = Speed * 10;
    }
}

class Leaver : StateTreeScriptTask {
    var Given: int32 = 0;

    override fn ReceiveTick(_: float32) {
        Given = 100;
        FinishTask(true);
    }

    override fn ReceiveStateCompleted(_: StateTreeRunStatus) {
        if (Given == 100) {
            Log.Warning("completed with 100");
        }
    }

    override fn ReceiveExitState(_: StateTreeScriptTransition) {
        if (Given == 100) {
            Log.Warning("exited with 100");
        } else if (Given == 5) {
            Log.Warning("exited with 5");
        }
    }
}
)";

// Mover의 필드 형식만 다르다.
constexpr StringView ChangedText = R"(class Mover : StateTreeScriptTask {
    var Speed: string = "fast";
    var Label: int32 = 2;
    var AtEnter: int32 = 0;
    var Total: int32 = 0;
    var Word: string = "";
}

class Leaver : StateTreeScriptTask {
    var Given: int32 = 0;
}
)";

constexpr StringView Names[] = {"Mover",       "Mover.Speed", "Mover.Label", "Mover.AtEnter",
                                "Mover.Total", "Mover.Word",  "Leaver",      "Leaver.Given"};
constexpr ScriptProgram Program{ProgramText, Names};
constexpr int SettleTicks = 3;
constexpr int32 FirstSpeed = 5;
constexpr int32 NextSpeed = 8;
// Reader(ProbeTask)는 Tick마다 받은 값에 1을 더한다.
constexpr int32 ReaderStep = 1;

// inputs{Speed ← 전역 Value, Label}, outputs{Total → 다음 task Reader의 value}인 tree다.
struct MoverTree : ScriptTaskTree {
    // feedLabel이면 Label도 전역 Value에서 온다.
    explicit MoverTree(bool feedLabel = false) noexcept : ScriptTaskTree(Program, "Mover") {
        const IntMember inputs[] = {{"Speed", 0}, {"Label", 7}};
        const IntMember outputs[] = {{"Total", -1}};
        const Guid parameters = state_tree_parameter_test::AddGlobals(*this, FirstSpeed);
        const ObjectHandle probe = Task(act, "Reader");
        ready = ready && !probe.IsNull() && MakeIntBag(*this, inputs, task->instance.inputs) &&
                MakeIntBag(*this, outputs, task->instance.outputs);
        if (!ready) {
            return;
        }

        reader = Get<ProbeTask>(probe)->id;
        const StateTreeBindingSegment value = state_tree_parameter_test::ProbeField(*this, "value");
        ready = FeedScriptInput<NodeData>(*this, parameters, task->id, 0) &&
                (!feedLabel || FeedScriptInput<NodeData>(*this, parameters, task->id, 1)) &&
                FeedFromOutput<NodeData>(*this, task->id, 0, reader,
                                         Span<const StateTreeBindingSegment>(&value, 1));
    }

    Guid reader;
};

// 이름표 셋의 로그 이름이다.
constexpr StringView TableNames[] = {"state link", "dispatcher", "listener"};
constexpr int TableCount = 3;

struct NameCase {
    StringView first;
    StringView second;
    // 표 이름 앞에 오는 오류 문구다. 비면 받는다.
    StringView reason;
};

constexpr NameCase NameCases[] = {
    {"Go", "go", ""}, {"Go", "", "has a"}, {"Go", "Go", "has more than one"}};

enum class BadValue : uint8 {
    MissingField,
    WrongType,
    BothWays
};

bool Break(ScriptTaskTree& tree, BadValue bad) noexcept {
    NodeData& data = tree.task->instance;
    switch (bad) {
    case BadValue::MissingField: {
        // 이름은 대소문자를 가린다.
        const IntMember inputs[] = {{"speed", 1}};
        return MakeIntBag(tree, inputs, data.inputs);
    }
    case BadValue::WrongType: {
        const IntMember outputs[] = {{"Word", 1}};
        return MakeIntBag(tree, outputs, data.outputs);
    }
    case BadValue::BothWays: {
        const IntMember both[] = {{"Speed", 1}};
        return MakeIntBag(tree, both, data.inputs) && MakeIntBag(tree, both, data.outputs);
    }
    }

    return false;
}

} // namespace

// 만들 때는 모든 inputs가 첫 호출 전에 들어가고, 그 뒤에는 이어진 것만 다시 쓴다. outputs는 부른
// 뒤마다 다음 노드가 읽을 수 있다.
TEST(StateTreeScriptTask_MovesValues) {
    Logs logs;
    MoverTree tree;
    REQUIRE(tree.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    const ObjectHandle object = run.ObjectOf(tree.task->id);
    CHECK(scene.IntIs(object, "Mover.AtEnter", FirstSpeed));
    CHECK(scene.IntIs(object, "Mover.Label", 8));
    CHECK(run.DataOf<TestTaskInstanceData>(tree.reader)->value == FirstSpeed * 10);

    REQUIRE(run.SetValue(tree, NextSpeed));
    run.Ticks(1);
    CHECK(scene.IntIs(object, "Mover.Speed", NextSpeed));
    CHECK(scene.IntIs(object, "Mover.Label", 8));
    CHECK(run.DataOf<TestTaskInstanceData>(tree.reader)->value == NextSpeed * 10 + ReaderStep);
    CHECK(logs.Warnings() == 0);

    // Tick의 복사를 끄면 들어갈 때의 값이 남는다.
    MoverTree still;
    REQUIRE(still.ready);
    still.task->shouldCopyBoundPropertiesOnTick = false;
    ScriptRun other(still.Build(), scene);
    REQUIRE(other.Start() == StateTreeRunStatus::Running && other.SetValue(still, NextSpeed));
    other.Ticks(1);
    CHECK(scene.IntIs(other.ObjectOf(still.task->id), "Mover.Speed", FirstSpeed));
}

// 맞지 않는 멤버는, 클래스가 등록돼 있으면 컴파일이 거부하고 아니면 객체를 만들 때 실패한다. 두
// 묶음에 함께 있는 이름은 늘 컴파일 오류다.
TEST(StateTreeScriptTask_RejectsBadValues) {
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    for (const BadValue bad : {BadValue::MissingField, BadValue::WrongType, BadValue::BothWays}) {
        const StringView reason =
            bad == BadValue::BothWays ? "in both its inputs and its outputs" : "can't connect";
        {
            Logs logs;
            ScriptTaskTree tree(Program, "Mover");
            RegisteredScripts registered(tree, Program);
            REQUIRE(tree.ready && registered.ready && Break(tree, bad));
            CHECK(tree.Build().Get() == nullptr);
            CHECK(logs.Contains(reason));
        }

        Logs logs;
        ScriptTaskTree tree(Program, "Mover");
        REQUIRE(tree.ready && Break(tree, bad));
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        CHECK((templ.Get() == nullptr) == (bad == BadValue::BothWays));
        if (templ.Get() != nullptr) {
            ScriptRun run(templ, scene);
            CHECK(run.Start() == StateTreeRunStatus::Running);
            run.Ticks(SettleTicks);
            CHECK(run.exec.ActiveIs("Root.Failed"));
        }

        CHECK(logs.Contains(reason));
    }

    MoverTree good;
    RegisteredScripts registered(good, Program);
    REQUIRE(good.ready && registered.ready);
    CHECK(good.Build().Get() != nullptr);
}

// 나갈 때의 복사는 shouldCopyBoundPropertiesOnExitState만 정하고, 상태가 끝날 때는 다시 쓰지
// 않는다. 그래서 스크립트가 바꾼 값을 ReceiveStateCompleted가 본다.
TEST(StateTreeScriptTask_CopiesOnExit) {
    for (const bool copies : {true, false}) {
        Logs logs;
        ScriptTaskTree tree(Program, "Leaver");
        const IntMember inputs[] = {{"Given", 0}};
        const Guid parameters = state_tree_parameter_test::AddGlobals(tree, FirstSpeed);
        REQUIRE(tree.ready && MakeIntBag(tree, inputs, tree.task->instance.inputs));
        REQUIRE(FeedScriptInput<NodeData>(tree, parameters, tree.task->id, 0));
        tree.task->shouldCopyBoundPropertiesOnExitState = copies;
        ScriptScene scene(Program);
        REQUIRE(scene.ready);
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.Done"));
        const StringView expected[] = {"completed with 100",
                                       copies ? "exited with 5" : "exited with 100"};
        CHECK(LoggedExactly(logs, expected));
    }
}

// 다시 적용한 스크립트에서 필드의 형식이 바뀌면 그 값만 옮기지 않고 한 번 알린다. 나머지 값은
// 계속 들어간다.
TEST(StateTreeScriptTask_ReappliedClass) {
    Logs logs;
    MoverTree tree(true);
    REQUIRE(tree.ready);
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);

    // 같은 프로그램이면 그대로 이어진다.
    REQUIRE(scene.Reapply(ProgramText));
    REQUIRE(run.SetValue(tree, NextSpeed));
    run.Ticks(1);
    CHECK(run.DataOf<TestTaskInstanceData>(tree.reader)->value == NextSpeed * 10 + ReaderStep);
    CHECK(!logs.Contains("could not copy"));

    REQUIRE(scene.Reapply(ChangedText));
    REQUIRE(run.SetValue(tree, FirstSpeed));
    run.Ticks(SettleTicks);
    CHECK(run.exec.ActiveIs("Root.Act"));
    CHECK(scene.IntIs(run.ObjectOf(tree.task->id), "Mover.Label", FirstSpeed));
    CHECK(run.DataOf<TestTaskInstanceData>(tree.reader)->value == NextSpeed * 10 + ReaderStep);
    CHECK(logs.Contains("script node Subject could not copy Speed: TypeMismatch"));
    CHECK(logs.Warnings() == 1);
}

// 클래스가 비었거나 기반 자신이면 컴파일하지 않고, World 접근이 없는 실행은 시작하지 못한다.
TEST(StateTreeScriptNode_CompileErrors) {
    {
        Logs logs;
        TaskTree<StateTreeScriptTaskNode> tree(TypeId{});
        REQUIRE(tree.ready);
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Contains("has no script class"));

        tree.task->scriptClass = ClassRef<StateTreeScriptTask>::Of<StateTreeScriptTask>();
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Contains("must use a Sparks class derived from StateTreeScriptTask"));
    }

    // 세 이름표는 이름이 비었거나 겹치면 안 된다. 이름은 대소문자를 가린다.
    const auto nothing = [](auto&) noexcept {};
    for (int table = 0; table < TableCount; ++table) {
        for (const NameCase& entry : NameCases) {
            Logs logs;
            ScriptTaskTree tree(Program, "Mover");
            REQUIRE(tree.ready);
            for (const StringView name : {entry.first, entry.second}) {
                switch (table) {
                case 0:
                    REQUIRE(AddEntry(tree, tree.task->stateLinks, name, nothing));
                    break;
                case 1:
                    REQUIRE(AddEntry(tree, tree.task->instance.dispatchers, name, nothing));
                    break;
                default:
                    REQUIRE(AddEntry(tree, tree.task->instance.listeners, name, nothing));
                    break;
                }
            }

            const bool accepted = entry.reason.IsEmpty();
            CHECK((tree.Build().Get() != nullptr) == accepted);
            StringBuilder<96> reason(tree.scene.env.allocator);
            reason.Append(entry.reason).Append(" ").Append(TableNames[table]);
            CHECK(accepted ? logs.Errors() == 0 : logs.Contains(reason.View()));
        }
    }

    Logs logs;
    ScriptTaskTree tree(Program, "Mover");
    REQUIRE(tree.ready);
    ExecRun run(tree.Build(), tree.scene.env.allocator);
    REQUIRE(run.ready);
    CHECK(run.context.Start() == StateTreeRunStatus::Failed);
    CHECK(logs.Errors() == 1);
}

} // namespace state_tree_script_value_tests_file

} // namespace rocks::test
