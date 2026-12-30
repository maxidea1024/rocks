#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <TestSupport/Test.h>

// 스크립트 노드가 떼어 낸 비동기(Sparks Launch)와 호출 중 정지 시험이다(Docs/Design/AiRuntime
// 14.12절 "미룬 시험"): 기다린 뒤 끝내기, 중단·끝·파괴·service 꺼짐이 기다리는 실행을 끊는 것.
// 트리는 Selector [Main(Gate, LowerPriority·Self), Sequence(Drip service) [Script, Next]]이다.
// Main과 Next는 늘 실행 중으로 남는다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_async_tests_file {

namespace {

using Kind = BlackboardKeyKind;

constexpr StringView GateName = "Gate";
constexpr StringView MainName = "Main";
constexpr StringView ScriptName = "Script";
constexpr StringView NextName = "Next";
constexpr StringView DripName = "Drip";
constexpr StringView FlagKey = "Flag";
constexpr StringView StopKey = "Stop";
// 스크립트가 기다리는 frame 수(아래 글의 Wait 반복)보다 길다. 끊긴 실행이 남았으면 이 안에
// 깨어난다.
constexpr int PastWait = 20;

constexpr StringView AsyncText = R"(class Gate : BtScriptDecorator {
    @edit var Flag = BlackboardScriptKey(KeyName: "Flag");

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        return BlackboardValueAsBool(Flag);
    }
}

// 8 frame을 기다린 뒤 끝낸다. Woke는 깨어난 실행 번호를 자릿수로 잇는다.
class Sleeper : BtScriptTask {
    var Runs: int = 0;
    var Woke: int = 0;

    async fn Finish(run: int) {
        for (_ in 0..<8) {
            await NextTick();
        }

        Woke = Woke * 10 + run;
        FinishExecute(true);
    }

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        Launch(Finish(Runs));
    }
}

// 기다리는 실행을 남긴 채 그 자리에서 끝난다.
class Hasty : BtScriptTask {
    var Woke: int = 0;

    async fn Late() {
        await NextTick();
        Woke = Woke + 1;
        FinishExecute(false);
    }

    override fn ReceiveExecute(_: Actor?) {
        Launch(Late());
        FinishExecute(true);
    }
}

// 중단도 기다린 뒤 끝낸다.
class Patient : BtScriptTask {
    async fn End() {
        for (_ in 0..<8) {
            await NextTick();
        }

        FinishAbort();
    }

    override fn ReceiveExecute(_: Actor?) {
    }

    override fn ReceiveAbort(_: Actor?) {
        Launch(End());
    }
}

// 켜질 때 건 실행은 꺼질 때 끊기고, 꺼짐 통지 안에서 건 실행은 남는다.
class Dripper : BtScriptService {
    var Marks: int = 0;

    async fn Mark(value: int) {
        for (_ in 0..<12) {
            await NextTick();
        }

        Marks = Marks * 10 + value;
    }

    override fn ReceiveActivation(_: Actor?) {
        Launch(Mark(1));
    }

    override fn ReceiveDeactivation(_: Actor?) {
        Launch(Mark(2));
    }
}

// 호출 안에서 blackboard를 바꾸고, 그 관찰자가 트리를 멈춘다. 돌아온 뒤에도 자기 필드를 쓴다.
class Quitter : BtScriptTask {
    @edit var Stop = BlackboardScriptKey(KeyName: "Stop");
    var Steps: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        SetBlackboardValueAsBool(Stop, true);
        Steps = Steps + 1;
    }
}
)";

constexpr StringView AsyncNames[] = {
    "Gate",    "Gate.Flag",    "Sleeper",       "Sleeper.Runs", "Sleeper.Woke",
    "Hasty",   "Hasty.Woke",   "Patient",       "Dripper",      "Dripper.Marks",
    "Quitter", "Quitter.Stop", "Quitter.Steps",
};

constexpr ScriptProgram AsyncProgram{AsyncText, AsyncNames};

// World보다 먼저 선언한다.
struct AsyncTree {
    explicit AsyncTree(StringView scriptClass, bool withService = false) noexcept {
        const ObjectHandle tree = scene.Tree(1);
        const ObjectHandle root = scene.Node<BtSelector>(tree);
        const ObjectHandle main = MakeTask(scene, tree, MainName);
        const ObjectHandle branch = scene.Node<BtSequence>(tree);
        const ObjectHandle script = scene.Node<BtTaskScriptNode>(tree, ScriptName);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        const ObjectHandle gate = scene.Node<BtDecoratorScriptNode>(tree, GateName);
        scene.control.For(MainName).result = BtNodeResult::InProgress;
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        BtTaskScriptNode* const task = scene.Get<BtTaskScriptNode>(script);
        BtDecoratorScriptNode* const decorator = scene.Get<BtDecoratorScriptNode>(gate);
        if (task == nullptr || decorator == nullptr) {
            return;
        }

        task->scriptClass = ClassRef<BtScriptTask>(AsyncProgram.ClassId(scriptClass));
        decorator->scriptClass = ClassRef<BtScriptDecorator>(AsyncProgram.ClassId("Gate"));
        decorator->flowAbortMode = BtFlowAbortMode::Both;
        const ObjectHandle board = scene.Board(1);
        if (!scene.AddKey(board, FlagKey, Kind::Bool) ||
            !scene.AddKey(board, StopKey, Kind::Bool) || !scene.SetBoard(tree, board) ||
            !scene.SetRoot(tree, root) || !scene.AddChild(root, main) ||
            !scene.AddChild(root, branch) || !scene.AddChild(branch, script) ||
            !scene.AddChild(branch, next) || !scene.AddDecorator<BtTaskNode>(main, gate)) {
            return;
        }

        if (withService && !AddDrip(tree, script)) {
            return;
        }

        auto built = scene.Build(tree);
        ready = built.IsOk() || FailWith("build", ErrorCodeName(built.Error()));
        if (ready) {
            set = built.Value();
        }
    }

    bool AddDrip(ObjectHandle tree, ObjectHandle script) noexcept {
        const ObjectHandle drip = scene.Node<BtServiceScriptNode>(tree, DripName);
        BtServiceScriptNode* const service = scene.Get<BtServiceScriptNode>(drip);
        if (service == nullptr) {
            return false;
        }

        service->scriptClass = ClassRef<BtScriptService>(AsyncProgram.ClassId("Dripper"));
        return scene.AddService<BtTaskNode>(script, drip);
    }

    usize Runs(StringView name) const noexcept {
        return ExecuteRuns(scene, name);
    }

    ai_bt_test::TreeEnv scene;
    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

bool SetFlag(ScriptBtWorld& world, ObjectHandle brain, bool value) noexcept {
    return world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        CHECK(board.SetValueAsBool(board.Layout()->KeyIdByText(FlagKey), value));
    });
}

// brain이 쥔 객체 가운데 name 필드가 있는 것이다(없으면 null).
ObjectHandle ObjectWith(ScriptBtWorld& world, ObjectHandle brain, StringView name) noexcept {
    ObjectHandle held[4];
    usize count = 0;
    CHECK(
        world.world->With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
            for (const ObjectHandle object : value.ScriptNodeObjects()) {
                if (count < sizeof(held) / sizeof(held[0])) {
                    held[count++] = object;
                }
            }
        }));
    for (usize index = 0; index < count; ++index) {
        if (world.ReadInt(held[index], name)) {
            return held[index];
        }
    }

    return {};
}

} // namespace

// 기다린 뒤 부른 FinishExecute가 실행을 끝낸다.
TEST(BtScriptAsync_FinishAfterWait) {
    Logs logs;
    AsyncTree tree("Sleeper");
    REQUIRE(tree.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(
        world.RunUntil([&] { return world.Status(brain, ScriptName) == BtTaskStatus::Active; }));
    CHECK(tree.Runs(NextName) == 0);
    REQUIRE(world.RunUntil([&] { return tree.Runs(NextName) == 1; }));
    const ObjectHandle sleeper = ObjectWith(world, brain, "Sleeper.Woke");
    REQUIRE(!sleeper.IsNull());
    CHECK(world.IntIs(sleeper, "Sleeper.Runs", 1));
    CHECK(world.IntIs(sleeper, "Sleeper.Woke", 1));
    CHECK(logs.Warnings() == 0);
}

// 중단된 실행이 기다리던 것은 깨어나지 않는다: 같은 객체의 다음 실행은 자기 기다림으로만 끝난다.
TEST(BtScriptAsync_AbortCancelsWait) {
    Logs logs;
    AsyncTree tree("Sleeper");
    REQUIRE(tree.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(
        world.RunUntil([&] { return world.Status(brain, ScriptName) == BtTaskStatus::Active; }));
    const ObjectHandle sleeper = ObjectWith(world, brain, "Sleeper.Woke");
    REQUIRE(!sleeper.IsNull());

    REQUIRE(SetFlag(world, brain, true));
    REQUIRE(world.RunUntil([&] { return tree.Runs(MainName) == 1; }));
    CHECK(world.IntIs(sleeper, "Sleeper.Woke", 0));
    REQUIRE(SetFlag(world, brain, false));
    REQUIRE(world.RunUntil([&] { return world.IntAtLeast(sleeper, "Sleeper.Runs", 2); }));
    CHECK(world.IntIs(sleeper, "Sleeper.Woke", 0));
    REQUIRE(world.RunUntil([&] { return tree.Runs(NextName) == 1; }));
    CHECK(world.IntIs(sleeper, "Sleeper.Woke", 2));
    world.Frames(PastWait);
    CHECK(world.IntIs(sleeper, "Sleeper.Woke", 2));
    CHECK(logs.Warnings() == 0);
}

// 그 자리에서 끝난 실행이 남긴 기다림도 끊는다(UE OnTaskFinished).
TEST(BtScriptAsync_FinishCancelsWait) {
    Logs logs;
    AsyncTree tree("Hasty");
    REQUIRE(tree.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return tree.Runs(NextName) == 1; }));
    world.Frames(PastWait);
    const ObjectHandle hasty = ObjectWith(world, brain, "Hasty.Woke");
    REQUIRE(!hasty.IsNull());
    CHECK(world.IntIs(hasty, "Hasty.Woke", 0));
    CHECK(tree.Runs(NextName) == 1);
    CHECK(logs.Warnings() == 0);
}

// 중단을 기다린 뒤 끝내면 기다리던 정지가 마저 간다. 강제 정지는 객체를 파괴하고 그 기다림도
// 끊는다(깨어났으면 FinishAbort가 Warning을 낸다).
TEST(BtScriptAsync_AbortWait) {
    Logs logs;
    AsyncTree calm("Patient");
    AsyncTree forced("Patient");
    REQUIRE(calm.ready);
    REQUIRE(forced.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle first = world.BoardBrain(calm.set);
    const ObjectHandle second = world.BoardBrain(forced.set);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    REQUIRE(world.StartTree(first, calm.set));
    REQUIRE(world.StartTree(second, forced.set));
    REQUIRE(world.RunUntil([&] {
        return world.Status(first, ScriptName) == BtTaskStatus::Active &&
               world.Status(second, ScriptName) == BtTaskStatus::Active;
    }));

    world.StopTree(first);
    CHECK(world.Status(first, ScriptName) == BtTaskStatus::Aborting);
    world.Frames(1);
    CHECK(world.Status(first, ScriptName) == BtTaskStatus::Aborting);
    REQUIRE(world.RunUntil([&] { return world.NodeObjectCount(first) == 0; }));
    CHECK(logs.Warnings() == 0);

    world.StopTree(second);
    world.Frames(1);
    CHECK(world.Status(second, ScriptName) == BtTaskStatus::Aborting);
    world.StopTree(second, BtStopMode::Forced);
    CHECK(world.NodeObjectCount(second) == 0);
    CHECK(logs.Warnings() == 1);
    world.Frames(PastWait);
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
}

// service가 꺼지면 켜져 있을 때 건 기다림을 먼저 끊고 꺼짐을 알린다(UE :72). 통지가 건 것은 남는다.
TEST(BtScriptAsync_ServiceDeactivationCancels) {
    Logs logs;
    AsyncTree tree("Sleeper", true);
    REQUIRE(tree.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));

    // Sleeper가 8 frame 뒤 끝나 service가 꺼진다. 12 frame을 기다리던 1은 오지 않는다.
    REQUIRE(world.RunUntil([&] { return tree.Runs(NextName) == 1; }));
    const ObjectHandle dripper = ObjectWith(world, brain, "Dripper.Marks");
    REQUIRE(!dripper.IsNull());
    CHECK(world.IntIs(dripper, "Dripper.Marks", 0));
    world.Frames(PastWait);
    CHECK(world.IntIs(dripper, "Dripper.Marks", 2));
    CHECK(logs.Warnings() == 0);
}

// ReceiveExecute 안에서 트리가 멈춘다: 객체는 그 호출이 끝날 때까지 살아 있고 그 뒤 파괴된다.
TEST(BtScriptAsync_StopInsideExecute) {
    Logs logs;
    AsyncTree tree("Quitter");
    REQUIRE(tree.ready);
    ScriptBtWorld world(AsyncProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());

    ObjectHandle quitter;
    bool aliveInside = false;
    int32 stops = 0;
    REQUIRE(world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        auto observed =
            board.RegisterObserver(board.Layout()->KeyIdByText(StopKey), nullptr,
                                   BlackboardObserver::CreateLambda(
                                       [&](const BlackboardComponent&, BlackboardKey) noexcept {
                                           ++stops;
                                           quitter = ObjectWith(world, brain, "Quitter.Steps");
                                           world.StopTree(brain, BtStopMode::Forced);
                                           aliveInside = world.Alive(quitter);
                                           return BlackboardNotificationResult::RemoveObserver;
                                       }));
        CHECK(observed);
    }));
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return stops == 1; }));
    CHECK(aliveInside);
    world.Frames(1);
    CHECK(!quitter.IsNull());
    CHECK(!world.Alive(quitter));
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(world.StackSize(brain) == 0);
    world.Frames(PastWait);
    CHECK(tree.Runs(NextName) == 0);
    CHECK(logs.Errors() == 0);
}

} // namespace bt_script_async_tests_file
