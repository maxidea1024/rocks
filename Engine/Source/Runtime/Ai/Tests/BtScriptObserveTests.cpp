#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <TestSupport/Test.h>

// 스크립트 decorator의 blackboard 관찰 시험이다(Docs/Design/AiRuntime 14.9절 AI7c2): key가 바뀔
// 때의 판정(Self·LowerPriority·None), 관찰만 보는 설정, 관찰하지 않는 필드, 노드가 스스로 key를
// 바꾸는 때, 제 자신을 하위 트리로 돌리는 트리의 두 instance(AID110).
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_observe_tests_file {

namespace {

using Kind = BlackboardKeyKind;

constexpr StringView GateName = "Gate";
constexpr StringView MainName = "Main";
constexpr StringView NextName = "Next";
constexpr StringView AfterName = "After";
constexpr StringView HoldName = "Hold";
constexpr StringView FlagKey = "Flag";
constexpr StringView DepthKey = "Depth";
// 판정이 늘거나 늘지 않음을 지켜보는 frame 수다.
constexpr int SettleFrames = 5;
// 깊이 시험에서 바꿔 넣는 값이다(1 이상이면 새로 들어가지 못한다).
constexpr int32 ChangedDepth = 0;

constexpr StringView ObserveText = R"(class Watcher : BtScriptDecorator {
    @edit var Flag = BlackboardScriptKey(KeyName: "Flag");
    @edit var Same = BlackboardScriptKey(KeyName: "flag");
    @edit var Loose = BlackboardScriptKey(NoneIsAllowed: true);
    var Checks: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        Checks = Checks + 1;
        return BlackboardValueAsBool(Flag);
    }
}

// key 필드가 `@edit`이 아니라 관찰하지 않는다.
class Private : BtScriptDecorator {
    var Flag = BlackboardScriptKey(KeyName: "Flag");
    var Checks: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        Checks = Checks + 1;
        return BlackboardValueAsBool(Flag);
    }
}

// 관찰하는 key를 스스로 바꾸고, 그동안 늘어난 판정 수를 적는다.
class Echo : BtScriptDecorator {
    @edit var Flag = BlackboardScriptKey(KeyName: "Flag");
    @edit var Depth = BlackboardScriptKey(KeyName: "Depth");
    var Checks: int = 0;
    var Ticks: int = 0;
    var AtStart: int = -1;
    var AtTick: int = -1;
    var AtEnd: int = -1;

    fn Probe(): int {
        let before = Checks;
        SetBlackboardValueAsInt(Depth, BlackboardValueAsInt(Depth) + 1);
        return Checks - before;
    }

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        Checks = Checks + 1;
        return BlackboardValueAsBool(Flag);
    }

    override fn ReceiveObserverActivated(_: Actor?) {
        AtStart = Probe();
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        if (Ticks == 1) {
            AtTick = Probe();
        }
    }

    override fn ReceiveObserverDeactivated(_: Actor?) {
        AtEnd = Probe();
    }
}

// 깊이 0에서 들어간 instance만 참이다.
class Deep : BtScriptDecorator {
    @edit var Depth = BlackboardScriptKey(KeyName: "Depth");
    var Entries: int = 0;
    var Checks: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        Checks = Checks + 1;
        return Entries > 0 || BlackboardValueAsInt(Depth) < 1;
    }

    override fn ReceiveExecutionStart(_: Actor?) {
        Entries = Entries + 1;
        SetBlackboardValueAsInt(Depth, BlackboardValueAsInt(Depth) + 1);
    }
}
)";

constexpr StringView ObserveNames[] = {
    "Watcher",    "Watcher.Flag", "Watcher.Same",   "Watcher.Loose", "Watcher.Checks",
    "Private",    "Private.Flag", "Private.Checks", "Echo",          "Echo.Flag",
    "Echo.Depth", "Echo.Checks",  "Echo.Ticks",     "Echo.AtStart",  "Echo.AtTick",
    "Echo.AtEnd", "Deep",         "Deep.Depth",     "Deep.Entries",  "Deep.Checks",
};

constexpr ScriptProgram ObserveProgram{ObserveText, ObserveNames};

ObjectHandle MakeGate(ai_bt_test::TreeEnv& scene, ObjectHandle tree, StringView scriptClass,
                      BtFlowAbortMode mode, bool onlyChanges) noexcept {
    const ObjectHandle gate = scene.Node<BtDecoratorScriptNode>(tree, GateName);
    BtDecoratorScriptNode* const data = scene.Get<BtDecoratorScriptNode>(gate);
    if (data == nullptr) {
        return {};
    }

    data->scriptClass = ClassRef<BtScriptDecorator>(ObserveProgram.ClassId(scriptClass));
    data->flowAbortMode = mode;
    data->checkConditionOnlyBlackboardChanges = onlyChanges;
    return gate;
}

// tree에 Flag(Bool)와 Depth(Int)가 있는 blackboard를 준다.
bool GiveBoard(ai_bt_test::TreeEnv& scene, ObjectHandle tree) noexcept {
    const ObjectHandle board = scene.Board(1);
    return scene.AddKey(board, FlagKey, Kind::Bool) && scene.AddKey(board, DepthKey, Kind::Int) &&
           scene.SetBoard(tree, board);
}

// Selector [Main(Gate), Next]다. 두 task는 늘 실행 중으로 남는다. World보다 먼저 선언한다.
struct WatchTree {
    WatchTree(StringView scriptClass, BtFlowAbortMode mode, bool onlyChanges) noexcept {
        const ObjectHandle tree = scene.Tree(1);
        const ObjectHandle root = scene.Node<BtSelector>(tree);
        const ObjectHandle main = MakeTask(scene, tree, MainName);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        const ObjectHandle gate = MakeGate(scene, tree, scriptClass, mode, onlyChanges);
        scene.control.For(MainName).result = BtNodeResult::InProgress;
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        if (!scene.registered || gate.IsNull() || !GiveBoard(scene, tree) ||
            !scene.SetRoot(tree, root) || !scene.AddChild(root, main) ||
            !scene.AddChild(root, next) || !scene.AddDecorator<BtTaskNode>(main, gate)) {
            return;
        }

        auto built = scene.Build(tree);
        ready = built.IsOk() || FailWith("build", ErrorCodeName(built.Error()));
        if (ready) {
            set = built.Value();
        }
    }

    usize Runs(StringView name) const noexcept {
        return ExecuteRuns(scene, name);
    }

    ai_bt_test::TreeEnv scene;
    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

// Flag를 정하고 시작해, Flag대로 Main이나 Next가 돌 때까지 간 한 벌이다.
struct Watch {
    Watch(ScriptBtWorld& used, const WatchTree& watched, bool flag) noexcept
        : world(used), tree(watched), brain(used.BoardBrain(watched.set)) {
        ready = !brain.IsNull() && SetFlag(flag) && world.StartTree(brain, tree.set) &&
                world.RunUntil([&] { return tree.Runs(flag ? MainName : NextName) == 1; });
    }

    bool SetFlag(bool value) noexcept {
        return world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
            CHECK(board.SetValueAsBool(board.Layout()->KeyIdByText(FlagKey), value));
        });
    }

    // 노드 객체의 정수 필드다(읽지 못하면 시험 실패 뒤 -1).
    int64 Int(StringView name) noexcept {
        auto read = world.ReadInt(world.NodeObject(brain), name);
        CHECK(read);
        return read ? read.Value() : -1;
    }

    ScriptBtWorld& world;
    const WatchTree& tree;
    ObjectHandle brain;
    bool ready = false;
};

} // namespace

// 관찰만 보는 decorator: tick마다 판정하지 않고, 관찰하는 key가 바뀔 때 한 번(두 필드가 같은
// key여도) 판정한다. Self는 거짓이 되면 떠나고, 떠난 뒤에는 관찰하지 않는다.
TEST(BtScriptObserve_SelfOnChange) {
    Logs logs;
    WatchTree tree("Watcher", BtFlowAbortMode::Self, true);
    REQUIRE(tree.ready);
    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    Watch watch(world, tree, true);
    REQUIRE(watch.ready);
    const int64 entered = watch.Int("Watcher.Checks");
    world.Frames(SettleFrames);
    CHECK(watch.Int("Watcher.Checks") == entered);
    // 같은 값은 바뀐 것이 아니다.
    CHECK(watch.SetFlag(true));
    CHECK(watch.Int("Watcher.Checks") == entered);

    REQUIRE(watch.SetFlag(false));
    CHECK(watch.Int("Watcher.Checks") == entered + 1);
    REQUIRE(world.RunUntil([&] { return tree.Runs(NextName) == 1; }));
    const int64 left = watch.Int("Watcher.Checks");
    REQUIRE(watch.SetFlag(true));
    world.Frames(SettleFrames);
    CHECK(watch.Int("Watcher.Checks") == left);
    CHECK(tree.Runs(MainName) == 1);

    // 트리를 멈춘 뒤의 변경은 사라진 객체를 부르지 않는다.
    world.StopTree(watch.brain);
    CHECK(watch.SetFlag(false));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// LowerPriority: Next가 도는 동안 관찰하고, 참이 되면 Main으로 간다. 들어간 뒤에는 관찰하지 않는다.
TEST(BtScriptObserve_LowerPriorityOnChange) {
    Logs logs;
    WatchTree tree("Watcher", BtFlowAbortMode::LowerPriority, true);
    REQUIRE(tree.ready);
    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    Watch watch(world, tree, false);
    REQUIRE(watch.ready);
    const int64 waiting = watch.Int("Watcher.Checks");
    world.Frames(SettleFrames);
    CHECK(watch.Int("Watcher.Checks") == waiting);
    CHECK(tree.Runs(MainName) == 0);

    REQUIRE(watch.SetFlag(true));
    REQUIRE(world.RunUntil([&] { return tree.Runs(MainName) == 1; }));
    CHECK(world.Status(watch.brain, NextName) == BtTaskStatus::Inactive);
    const int64 entered = watch.Int("Watcher.Checks");
    CHECK(entered > waiting);
    REQUIRE(watch.SetFlag(false));
    world.Frames(SettleFrames);
    CHECK(watch.Int("Watcher.Checks") == entered);
    CHECK(tree.Runs(NextName) == 1);
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 중단 모드가 없으면 관찰하지 않는다.
TEST(BtScriptObserve_NoneIgnoresChange) {
    Logs logs;
    WatchTree tree("Watcher", BtFlowAbortMode::None, false);
    REQUIRE(tree.ready);
    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    Watch watch(world, tree, true);
    REQUIRE(watch.ready);
    const int64 entered = watch.Int("Watcher.Checks");
    REQUIRE(watch.SetFlag(false));
    world.Frames(SettleFrames);
    CHECK(watch.Int("Watcher.Checks") == entered);
    CHECK(tree.Runs(NextName) == 0);
    CHECK(logs.Warnings() == 0);
}

// 관찰만 보는 설정이 아니면 관찰하면서 tick마다도 판정한다. 관찰할 필드가 없으면 그 설정은 뜻이
// 없어 tick마다 판정하고, 바뀐 key는 다음 tick에 안다.
TEST(BtScriptObserve_TickChecks) {
    Logs logs;
    WatchTree both("Watcher", BtFlowAbortMode::Self, false);
    WatchTree hidden("Private", BtFlowAbortMode::Self, true);
    REQUIRE(both.ready);
    REQUIRE(hidden.ready);
    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    Watch bothWatch(world, both, true);
    Watch hiddenWatch(world, hidden, true);
    REQUIRE(bothWatch.ready);
    REQUIRE(hiddenWatch.ready);
    const int64 bothBefore = bothWatch.Int("Watcher.Checks");
    const int64 hiddenBefore = hiddenWatch.Int("Private.Checks");
    world.Frames(SettleFrames);
    const int64 bothAfter = bothWatch.Int("Watcher.Checks");
    const int64 hiddenAfter = hiddenWatch.Int("Private.Checks");
    CHECK(bothAfter == bothBefore + SettleFrames);
    CHECK(hiddenAfter == hiddenBefore + SettleFrames);

    REQUIRE(bothWatch.SetFlag(false));
    REQUIRE(hiddenWatch.SetFlag(false));
    CHECK(bothWatch.Int("Watcher.Checks") == bothAfter + 1);
    CHECK(hiddenWatch.Int("Private.Checks") == hiddenAfter);
    REQUIRE(world.RunUntil([&] { return both.Runs(NextName) == 1 && hidden.Runs(NextName) == 1; }));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 노드가 관찰하는 key를 스스로 바꾼다: 관찰 시작 통지 뒤에 관찰을 걸고, 끝 통지 전에 푼다(UE
// 순서). 그 사이 tick에서 바꾸면 그 호출 안에서 판정한다.
TEST(BtScriptObserve_OwnWrites) {
    Logs logs;
    WatchTree tree("Echo", BtFlowAbortMode::LowerPriority, true);
    REQUIRE(tree.ready);
    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    Watch watch(world, tree, false);
    REQUIRE(watch.ready);
    world.Frames(SettleFrames);
    CHECK(watch.Int("Echo.AtStart") == 0);
    CHECK(watch.Int("Echo.AtTick") == 1);
    CHECK(watch.Int("Echo.AtEnd") == -1);
    REQUIRE(watch.SetFlag(true));
    REQUIRE(world.RunUntil([&] { return tree.Runs(MainName) == 1; }));
    CHECK(watch.Int("Echo.AtEnd") == 0);
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 제 자신을 하위 트리로 한 번 더 돌리는 트리: 두 instance가 실행 노드 하나를 함께 쓴다. 안쪽이
// 끝나 관찰을 풀어도 바깥쪽 관찰은 남는다(AID110).
TEST(BtScriptObserve_NestedInstances) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Selector [Sequence(Gate) [Run(자신), After], Hold].
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree);
    const ObjectHandle branch = scene.Node<BtSequence>(tree);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(tree);
    const ObjectHandle after = MakeTask(scene, tree, AfterName);
    const ObjectHandle hold = MakeTask(scene, tree, HoldName, ai_fixture::TestNotifyTick);
    const ObjectHandle gate = MakeGate(scene, tree, "Deep", BtFlowAbortMode::Both, true);
    REQUIRE(!gate.IsNull());
    scene.control.For(AfterName).result = BtNodeResult::InProgress;
    scene.control.For(HoldName).result = BtNodeResult::InProgress;
    REQUIRE(GiveBoard(scene, tree));
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, branch));
    REQUIRE(scene.AddChild(root, hold));
    REQUIRE(scene.AddChild(branch, run));
    REQUIRE(scene.AddChild(branch, after));
    REQUIRE(scene.SetSubtree(run, tree));
    REQUIRE(scene.AddDecorator<BtCompositeNode>(branch, gate));
    auto built = scene.Build(tree);
    REQUIRE(built);

    ScriptBtWorld world(ObserveProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(built.Value());
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, HoldName) == 1; }));
    REQUIRE(world.StackSize(brain) == 2);
    REQUIRE(world.NodeObjectCount(brain) == 2);

    // 들어간 객체가 바깥쪽이다.
    ObjectHandle gates[2];
    REQUIRE(
        world.world->With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
            const Span<const ObjectHandle> held = value.ScriptNodeObjects();
            gates[0] = held[0];
            gates[1] = held[1];
        }));
    if (world.IntAtLeast(gates[1], "Deep.Entries", 1)) {
        const ObjectHandle first = gates[0];
        gates[0] = gates[1];
        gates[1] = first;
    }

    CHECK(world.IntIs(gates[0], "Deep.Entries", 1));
    CHECK(world.IntIs(gates[1], "Deep.Entries", 0));
    const auto setDepth = [&](int32 value) noexcept {
        return world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
            CHECK(board.SetValueAsInt(board.Layout()->KeyIdByText(DepthKey), value));
        });
    };

    // 둘 다 관찰한다. 안쪽도 stack의 첫 instance(실행 중인 바깥쪽)로 판정하므로(UE와 같다 —
    // 14.13절), 안쪽 조건이 통과하는 값으로 바꿔 바깥쪽 가지를 떠나지 않게 한다.
    auto outer = world.ReadInt(gates[0], "Deep.Checks");
    auto inner = world.ReadInt(gates[1], "Deep.Checks");
    REQUIRE(outer);
    REQUIRE(inner);
    REQUIRE(setDepth(ChangedDepth));
    CHECK(world.IntIs(gates[0], "Deep.Checks", outer.Value() + 1));
    CHECK(world.IntIs(gates[1], "Deep.Checks", inner.Value() + 1));

    // 안쪽 Hold가 끝나면 바깥쪽이 After로 간다.
    scene.control.For(HoldName).finishOnTick = true;
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, AfterName) == 1; }));
    REQUIRE(world.StackSize(brain) == 1);
    outer = world.ReadInt(gates[0], "Deep.Checks");
    REQUIRE(outer);
    REQUIRE(setDepth(ChangedDepth + 1));
    CHECK(world.IntIs(gates[0], "Deep.Checks", outer.Value() + 1));
    CHECK(world.Status(brain, AfterName) == BtTaskStatus::Active);
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

} // namespace bt_script_observe_tests_file
