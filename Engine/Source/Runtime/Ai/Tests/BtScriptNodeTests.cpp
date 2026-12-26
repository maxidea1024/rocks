#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiMessage.h>
#include <TestSupport/Test.h>

// Sparks 스크립트 task 노드 시험이다(Docs/Design/AiRuntime 14장 AI7a — 14.11절·14.12절): template
// 검사, 노드 객체 수명(BT instance마다 World에 만들고 정지 때 파괴, 하위 트리 보관·되살림은 같은
// 객체), 호출 규칙(구현 없음·AI 버전 우선·AI 버전만 경고·`base.` 호출), task 실행(동기 결과·tick
// 끝·중단·강제 정지·간격·메시지), 만들기 실패. Sparks 클래스는 동작마다 하나씩 둔다(필드로 동작을
// 바꾸면 객체 만들기와 첫 실행 사이의 시점에 기댄다). 스크립트 task 뒤의 "Next"는 늘 실행 중으로
// 남아 트리가 끝나지 않게 한다 — 트리 완료가 객체를 파괴하는 frame과 판정을 떼어 놓는다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_node_tests_file {

namespace {

// tick 간격 시험 값(초)이다 — frame 1/60 s의 2.4배라 3 frame마다 한 번이다.
constexpr float TickEvery = 0.04f;
constexpr int FramesAfterFirstTick = 6;
// 3 frame 간격의 지난 시간이다(UE FIntervalCountdown — interval − 남은 시간).
constexpr float ThreeFrames = static_cast<float>(3.0 * Frame);
// 하위 트리를 몇 번 다시 들어가 본다.
constexpr int64 SubtreeEntries = 3;
// 하위 트리 task가 멈춘 뒤 stack이 가라앉기를 기다리는 frame 수다.
constexpr int SettleFrames = 5;
// 메시지 요청 id다(맞는 것·다른 것).
constexpr int32 WaitedRequest = 7;
constexpr uint32 OtherRequest = 8;
constexpr uint32 AnyRequest = 123;

// 동작마다 클래스 하나다. 필드는 C++가 읽는 기록이다.
constexpr StringView TaskText = R"(class Quick : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishExecute(true);
    }
}

class Failing : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishExecute(false);
    }
}

// 실행 중으로 남고 tick 셋째에 끝난다. 중단은 FinishAbort를 기다린다.
class Patient : BtScriptTask {
    var Runs: int = 0;
    var Ticks: int = 0;
    var Aborts: int = 0;
    var Seen: int = 0;
    var AbortSeen: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        if (IsTaskExecuting()) {
            Seen = 1;
        }
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        if (Ticks >= 3) {
            FinishExecute(true);
        }
    }

    override fn ReceiveAbort(_: Actor?) {
        Aborts = Aborts + 1;
        if (IsTaskAborting()) {
            AbortSeen = 1;
        }
    }
}

// 실행 중으로 남고, 중단 안에서 FinishExecute로 끝낸다(중단 결과 Succeeded — UE 그대로).
class Yielding : BtScriptTask {
    var Runs: int = 0;
    var Aborts: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
    }

    override fn ReceiveAbort(_: Actor?) {
        Aborts = Aborts + 1;
        FinishExecute(true);
    }
}

// tick만 구현한다(실행은 latent로 시작한다). Last는 마지막 지난 시간이다.
class Ticker : BtScriptTask {
    var Ticks: int = 0;
    var Last: float32 = 0.0;

    override fn ReceiveTick(_: Actor?, deltaSeconds: float32) {
        Ticks = Ticks + 1;
        Last = deltaSeconds;
    }
}

// 아무것도 구현하지 않는다(Failed).
class Idle : BtScriptTask {
    var Runs: int = 0;
}

class Smart : BtScriptTask {
    var Ai: int = 0;
    var Plain: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
        FinishExecute(true);
    }

    override fn ReceiveExecute(_: Actor?) {
        Plain = Plain + 1;
        FinishExecute(true);
    }
}

class AiOnly : BtScriptTask {
    var Ai: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
        FinishExecute(true);
    }
}

// 실행 안 FinishAbort는 그 호출의 결과 Aborted다.
class Quitter : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        FinishAbort();
    }
}

// 실행 중으로 남는다(메시지가 끝낸다).
class Waiter : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
    }
}

// AI 버전 실행·tick·중단이다. 일반 tick도 있지만 AiController 주인이면 부르지 않는다.
class AiLatent : BtScriptTask {
    var Ai: int = 0;
    var Ticks: int = 0;
    var Plain: int = 0;
    var Aborts: int = 0;

    override fn ReceiveExecuteAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1;
    }

    override fn ReceiveTickAi(_: AiController?, _: Pawn?, _: float32) {
        Ticks = Ticks + 1;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Plain = Plain + 1;
    }

    override fn ReceiveAbortAi(_: AiController?, _: Pawn?) {
        Aborts = Aborts + 1;
    }
}

// 재정의 안에서 기반(C++ 빈 본문)을 부른다 — 구현 없음으로 보지 않는다(AID98).
class Based : BtScriptTask {
    var Runs: int = 0;

    override fn ReceiveExecute(owner: Actor?) {
        Runs = Runs + 1;
        base.ReceiveExecute(owner);
        FinishExecute(true);
    }
}

// 하위 트리 안에서 자기 instance 상태를 본다.
class Looper : BtScriptTask {
    var Runs: int = 0;
    var Seen: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Runs = Runs + 1;
        if (IsTaskExecuting()) {
            Seen = Seen + 1;
        }
        FinishExecute(true);
    }
}
)";

constexpr StringView TaskNames[] = {
    "Quick",         "Failing",         "Patient",        "Yielding",        "Ticker",
    "Idle",          "Smart",           "AiOnly",         "Quitter",         "Waiter",
    "AiLatent",      "Based",           "Looper",         "Quick.Runs",      "Failing.Runs",
    "Patient.Runs",  "Patient.Ticks",   "Patient.Aborts", "Patient.Seen",    "Patient.AbortSeen",
    "Yielding.Runs", "Yielding.Aborts", "Ticker.Ticks",   "Ticker.Last",     "Idle.Runs",
    "Smart.Ai",      "Smart.Plain",     "AiOnly.Ai",      "Quitter.Runs",    "Waiter.Runs",
    "AiLatent.Ai",   "AiLatent.Ticks",  "AiLatent.Plain", "AiLatent.Aborts", "Based.Runs",
    "Looper.Runs",   "Looper.Seen",
};

constexpr ScriptProgram TaskProgram{TaskText, TaskNames};

// 시험 트리 이름이다(로그 비교·조종 값).
constexpr StringView ScriptNodeName = "Script";
constexpr StringView NextName = "Next";
constexpr StringView HoldName = "Hold";
constexpr StringView MessageName = "Done";

// 로그 문구 조각이다(14.12절).
constexpr StringView CreateFailedText = "could not create script node Script";
constexpr StringView AiOnlyText =
    "Behavior tree script node Script implements only the AI version of ReceiveExecute";
constexpr StringView FinishOutsideText =
    "Behavior tree script task Script FinishExecute was called while the task is not executing";
constexpr StringView FinishAbortOutsideText =
    "Behavior tree script task Script FinishAbort was called while the task is not aborting";
constexpr StringView ForcedStopText = "stop was forced while tasks were aborting";

// 시험 트리 모양이다. Next는 늘 실행 중으로 남는다.
enum class ScriptShape : uint8 {
    // Sequence [Script, Next] — 스크립트가 성공하면 Next가 돈다.
    Sequence,
    // Selector [Script, Next] — 스크립트가 실패하면 Next가 돈다.
    Selector
};

// shape 모양의 [스크립트 task "Script", 시험 task "Next"(늘 실행 중)] 트리다(에셋 id treeId).
struct ScriptTree {
    ScriptTree(ai_bt_test::TreeEnv& scene, uint64 treeId, TypeId scriptClass, ScriptShape shape,
               float tickInterval = -1.0f) noexcept {
        tree = scene.Tree(treeId);
        const ObjectHandle root = shape == ScriptShape::Sequence ? scene.Node<BtSequence>(tree)
                                                                 : scene.Node<BtSelector>(tree);
        script = scene.Node<BtTaskScriptNode>(tree, ScriptNodeName);
        if (BtTaskScriptNode* data = scene.Get<BtTaskScriptNode>(script); data != nullptr) {
            data->scriptClass = ClassRef<BtScriptTask>(scriptClass);
            data->tickInterval = tickInterval;
        }

        const ObjectHandle next = MakeTask(scene, tree, NextName);
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        ready =
            scene.SetRoot(tree, root) && scene.AddChild(root, script) && scene.AddChild(root, next);
        if (ready) {
            auto built = scene.Build(tree);
            ready = built.IsOk();
            if (ready) {
                set = built.Value();
            }
        }
    }

    ObjectHandle tree;
    ObjectHandle script;
    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

usize NextRuns(const ai_bt_test::TreeEnv& scene) noexcept {
    return scene.events.CountOf(NextName, ai_fixture::TestEventKind::Execute);
}

} // namespace

// template: 클래스 null·기반 자신은 거부(Error), 등록되지 않은 클래스는 template 때 받는다(해석은
// instance 때 — AID90).
TEST(BtScript_TemplateChecksClass) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // 뿌리는 composite만 받는다 — Sequence 아래에 script node를 둔다.
    const ObjectHandle empty = scene.Tree(1);
    const ObjectHandle emptyRoot = scene.Node<BtSequence>(empty);
    const ObjectHandle emptyTask = scene.Node<BtTaskScriptNode>(empty, ScriptNodeName);
    REQUIRE(scene.SetRoot(empty, emptyRoot));
    REQUIRE(scene.AddChild(emptyRoot, emptyTask));
    auto noClass = scene.Build(empty);
    CHECK(!noClass);
    CHECK(logs.Contains("Behavior tree script node Script has no script class"));

    const ObjectHandle based = scene.Tree(2);
    const ObjectHandle baseRoot = scene.Node<BtSequence>(based);
    const ObjectHandle baseTask = scene.Node<BtTaskScriptNode>(based, ScriptNodeName);
    REQUIRE(scene.SetRoot(based, baseRoot));
    REQUIRE(scene.AddChild(baseRoot, baseTask));
    scene.Get<BtTaskScriptNode>(baseTask)->scriptClass = ClassRef<BtScriptTask>::Of<BtScriptTask>();
    auto baseClass = scene.Build(based);
    CHECK(!baseClass);
    CHECK(logs.Contains(
        "Behavior tree script node Script must use a Sparks class derived from BtScriptTask"));

    // Sparks 클래스는 에셋 Registry에 없다 — template은 TypeId만 쥔다.
    ScriptTree later(scene, 3, TaskProgram.ClassId("Quick"), ScriptShape::Sequence);
    CHECK(later.ready);
}

// 실행 안 FinishExecute(true)는 그 호출의 결과다(Sequence가 Next로 간다). 객체는 component 아래
// 하나이고 정지가 파괴한다.
TEST(BtScript_ExecuteFinishesInCall) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, TaskProgram.ClassId("Quick"), ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    const ObjectHandle node = world.NodeObject(brain);
    REQUIRE(!node.IsNull());
    CHECK(world.NodeObjectCount(brain) == 1);
    auto outer = world.world->Objects().GetOuter(world.world->Access(), node);
    CHECK((outer && outer.Value() == brain));
    CHECK(world.IntIs(node, "Quick.Runs", 1));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);

    world.StopTree(brain);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 실행 안 FinishExecute(false)는 실패다(Selector가 Next로 간다). 구현이 없어도 실패다.
// FinishAbort는 Aborted라 다음 실행을 요청하지 않는다(UE) — 트리가 그 자리에 멈춘다.
TEST(BtScript_FailureResults) {
    Logs logs;
    ai_bt_test::TreeEnv failScene;
    ai_bt_test::TreeEnv idleScene;
    ai_bt_test::TreeEnv quitScene;
    REQUIRE(failScene.registered);
    REQUIRE(idleScene.registered);
    REQUIRE(quitScene.registered);
    ScriptTree failing(failScene, 1, TaskProgram.ClassId("Failing"), ScriptShape::Selector);
    ScriptTree idle(idleScene, 1, TaskProgram.ClassId("Idle"), ScriptShape::Selector);
    ScriptTree quitting(quitScene, 1, TaskProgram.ClassId("Quitter"), ScriptShape::Selector);
    REQUIRE(failing.ready);
    REQUIRE(idle.ready);
    REQUIRE(quitting.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle failBrain = world.ActorBrain();
    const ObjectHandle idleBrain = world.ActorBrain();
    const ObjectHandle quitBrain = world.ActorBrain();
    REQUIRE(world.StartTree(failBrain, failing.set));
    REQUIRE(world.StartTree(idleBrain, idle.set));
    REQUIRE(world.StartTree(quitBrain, quitting.set, BtExecutionMode::Looped));
    REQUIRE(world.RunUntil([&] {
        auto quits = world.ReadInt(world.NodeObject(quitBrain), "Quitter.Runs");
        return NextRuns(failScene) == 1 && NextRuns(idleScene) == 1 && quits && quits.Value() == 1;
    }));
    CHECK(world.IntIs(world.NodeObject(failBrain), "Failing.Runs", 1));
    CHECK(world.IntIs(world.NodeObject(idleBrain), "Idle.Runs", 0));

    // Aborted는 다음 실행을 요청하지 않는다(UE RequestExecution(LastResult)는 Aborted·InProgress를
    // 거른다) — Looped여도 다시 시작하지 않고 Next도 돌지 않으며 트리는 멈춘 채 객체가 남는다.
    world.Frames(3);
    const ObjectHandle quitNode = world.NodeObject(quitBrain);
    CHECK(world.IntIs(quitNode, "Quitter.Runs", 1));
    CHECK(NextRuns(quitScene) == 0);
    CHECK(world.Status(quitBrain, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.Alive(quitNode));
    CHECK(logs.Warnings() == 0);
}

// latent: 실행 뒤 실행 중으로 남고(실행 안에서 IsTaskExecuting 참) tick 셋째의 FinishExecute로
// 끝난다. 끝난 뒤 FinishExecute·FinishAbort는 Warning 뒤 무시다(AID84).
TEST(BtScript_LatentTickFinish) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, TaskProgram.ClassId("Patient"), ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil(
        [&] { return world.Status(brain, ScriptNodeName) == BtTaskStatus::Active; }));
    const ObjectHandle node = world.NodeObject(brain);
    CHECK(world.IntIs(node, "Patient.Runs", 1));
    CHECK(world.IntIs(node, "Patient.Seen", 1));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.IntIs(node, "Patient.Ticks", 3));
    CHECK(world.IntIs(node, "Patient.Aborts", 0));

    CHECK(world.OnScript<BtScriptTask>(node, [](BtScriptTask& task) noexcept {
        CHECK(!task.IsTaskExecuting());
        task.FinishExecute(true);
        task.FinishAbort();
    }));
    CHECK(logs.Contains(FinishOutsideText));
    CHECK(logs.Contains(FinishAbortOutsideText));
    CHECK(world.Status(brain, NextName) == BtTaskStatus::Active);
}

// 중단: 구현이 있으면 FinishAbort까지 중단 중이다(C++가 부른다 — ReceiveAbort 안 IsTaskAborting
// 참). 중단 안 FinishExecute는 바로 끝낸다(UE — 중단 결과 Succeeded). 중단 중 강제 정지는 객체를
// 파괴한다.
TEST(BtScript_AbortPaths) {
    Logs logs;
    ai_bt_test::TreeEnv patientScene;
    ai_bt_test::TreeEnv yieldScene;
    ai_bt_test::TreeEnv forcedScene;
    REQUIRE(patientScene.registered);
    REQUIRE(yieldScene.registered);
    REQUIRE(forcedScene.registered);
    ScriptTree patient(patientScene, 1, TaskProgram.ClassId("Patient"), ScriptShape::Sequence);
    ScriptTree yielding(yieldScene, 1, TaskProgram.ClassId("Yielding"), ScriptShape::Sequence);
    ScriptTree forced(forcedScene, 1, TaskProgram.ClassId("Patient"), ScriptShape::Sequence);
    REQUIRE(patient.ready);
    REQUIRE(yielding.ready);
    REQUIRE(forced.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    const ObjectHandle other = world.ActorBrain();
    const ObjectHandle third = world.ActorBrain();
    REQUIRE(world.StartTree(brain, patient.set));
    REQUIRE(world.StartTree(other, yielding.set));
    REQUIRE(world.StartTree(third, forced.set));
    REQUIRE(world.RunUntil([&] {
        return world.Status(brain, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(other, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(third, ScriptNodeName) == BtTaskStatus::Active;
    }));

    // latent 중단 → FinishAbort.
    const ObjectHandle node = world.NodeObject(brain);
    world.StopTree(brain);
    CHECK(world.IntIs(node, "Patient.Aborts", 1));
    CHECK(world.IntIs(node, "Patient.AbortSeen", 1));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Aborting);
    CHECK(world.OnScript<BtScriptTask>(node, [](BtScriptTask& task) noexcept {
        CHECK(task.IsTaskAborting());
        task.FinishAbort();
    }));
    CHECK(world.Status(brain, ScriptNodeName) == BtTaskStatus::Inactive);

    // 기다리던 정지는 다음 tick이 마친다(UE bDeferredStopTree 대응 — requestedStop_).
    CHECK(world.NodeObjectCount(brain) == 1);
    world.Frames(1);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));

    // 중단 안 FinishExecute는 동기 결과라 정지가 그 자리에서 끝난다(객체도 파괴 — 필드는 읽을 수
    // 없다).
    const ObjectHandle yieldNode = world.NodeObject(other);
    world.StopTree(other);
    CHECK(world.Status(other, ScriptNodeName) == BtTaskStatus::Inactive);
    CHECK(world.NodeObjectCount(other) == 0);
    CHECK(!world.Alive(yieldNode));
    CHECK(logs.Warnings() == 0);

    // 중단 중 강제 정지는 Warning 뒤 파괴한다.
    const ObjectHandle forcedNode = world.NodeObject(third);
    world.StopTree(third);
    CHECK(world.Status(third, ScriptNodeName) == BtTaskStatus::Aborting);
    world.StopTree(third, BtStopMode::Forced);
    CHECK(logs.Contains(ForcedStopText));
    CHECK(world.NodeObjectCount(third) == 0);
    CHECK(!world.Alive(forcedNode));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
}

// tick 간격: 기본(−1)은 매 frame 그 dt, 0.04 s는 첫 tick(지난 시간 interval + dt) 뒤 3 frame마다
// 3 frame의 지난 시간이다(UE FIntervalCountdown).
TEST(BtScript_TickInterval) {
    Logs logs;
    ai_bt_test::TreeEnv everyScene;
    ai_bt_test::TreeEnv spacedScene;
    REQUIRE(everyScene.registered);
    REQUIRE(spacedScene.registered);
    ScriptTree every(everyScene, 1, TaskProgram.ClassId("Ticker"), ScriptShape::Sequence);
    ScriptTree spaced(spacedScene, 1, TaskProgram.ClassId("Ticker"), ScriptShape::Sequence,
                      TickEvery);
    REQUIRE(every.ready);
    REQUIRE(spaced.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle everyBrain = world.ActorBrain();
    const ObjectHandle spacedBrain = world.ActorBrain();
    REQUIRE(world.StartTree(everyBrain, every.set));
    REQUIRE(world.StartTree(spacedBrain, spaced.set));
    REQUIRE(world.RunUntil([&] {
        auto ticks = world.ReadInt(world.NodeObject(everyBrain), "Ticker.Ticks");
        return ticks && ticks.Value() == 1;
    }));
    const ObjectHandle everyNode = world.NodeObject(everyBrain);
    const ObjectHandle spacedNode = world.NodeObject(spacedBrain);
    CHECK(world.IntIs(spacedNode, "Ticker.Ticks", 1));
    CHECK(world.FloatNear(everyNode, "Ticker.Last", static_cast<float>(Frame)));
    CHECK(world.FloatNear(spacedNode, "Ticker.Last", TickEvery + static_cast<float>(Frame)));

    world.Frames(FramesAfterFirstTick);
    CHECK(world.IntIs(everyNode, "Ticker.Ticks", 1 + FramesAfterFirstTick));
    CHECK(world.IntIs(spacedNode, "Ticker.Ticks", 3));
    CHECK(world.FloatNear(spacedNode, "Ticker.Last", ThreeFrames));
    CHECK(logs.Warnings() == 0);
}

// AI 버전: 주인이 AiController면 AI 버전(실행·tick·중단), 일반 Actor면 일반 버전이다. AI 버전만
// 있고 주인이 일반 Actor면 아무것도 부르지 않고 실행 중으로 남으며 Warning 한 번이다(AID92).
TEST(BtScript_AiVersion) {
    Logs logs;
    ai_bt_test::TreeEnv smartScene;
    ai_bt_test::TreeEnv plainScene;
    ai_bt_test::TreeEnv onlyScene;
    ai_bt_test::TreeEnv latentScene;
    REQUIRE(smartScene.registered);
    REQUIRE(plainScene.registered);
    REQUIRE(onlyScene.registered);
    REQUIRE(latentScene.registered);
    ScriptTree smart(smartScene, 1, TaskProgram.ClassId("Smart"), ScriptShape::Sequence);
    ScriptTree plain(plainScene, 1, TaskProgram.ClassId("Smart"), ScriptShape::Sequence);
    ScriptTree only(onlyScene, 1, TaskProgram.ClassId("AiOnly"), ScriptShape::Sequence);
    ScriptTree latent(latentScene, 1, TaskProgram.ClassId("AiLatent"), ScriptShape::Sequence);
    REQUIRE(smart.ready);
    REQUIRE(plain.ready);
    REQUIRE(only.ready);
    REQUIRE(latent.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle controllerBrain = world.ControllerBrain();
    const ObjectHandle actorBrain = world.ActorBrain();
    const ObjectHandle onlyBrain = world.ActorBrain();
    const ObjectHandle latentBrain = world.ControllerBrain();
    REQUIRE(!controllerBrain.IsNull());
    REQUIRE(!latentBrain.IsNull());
    REQUIRE(world.StartTree(controllerBrain, smart.set));
    REQUIRE(world.StartTree(actorBrain, plain.set));
    REQUIRE(world.StartTree(onlyBrain, only.set));
    REQUIRE(world.StartTree(latentBrain, latent.set));
    REQUIRE(world.RunUntil([&] {
        auto ticks = world.ReadInt(world.NodeObject(latentBrain), "AiLatent.Ticks");
        return NextRuns(smartScene) == 1 && NextRuns(plainScene) == 1 && ticks &&
               ticks.Value() >= 1;
    }));
    const ObjectHandle controllerNode = world.NodeObject(controllerBrain);
    const ObjectHandle actorNode = world.NodeObject(actorBrain);
    CHECK(world.IntIs(controllerNode, "Smart.Ai", 1));
    CHECK(world.IntIs(controllerNode, "Smart.Plain", 0));
    CHECK(world.IntIs(actorNode, "Smart.Ai", 0));
    CHECK(world.IntIs(actorNode, "Smart.Plain", 1));
    CHECK(world.OnScript<BtScriptTask>(controllerNode, [](BtScriptTask& task) noexcept {
        CHECK(!task.OwnerController().Handle().IsNull());
    }));
    CHECK(world.OnScript<BtScriptTask>(actorNode, [](BtScriptTask& task) noexcept {
        CHECK(task.OwnerController().Handle().IsNull());
        CHECK(!task.OwnerActor().Handle().IsNull());
    }));

    // AI 버전 tick·중단.
    const ObjectHandle latentNode = world.NodeObject(latentBrain);
    CHECK(world.IntIs(latentNode, "AiLatent.Ai", 1));
    CHECK(world.IntIs(latentNode, "AiLatent.Plain", 0));
    world.StopTree(latentBrain);
    CHECK(world.IntIs(latentNode, "AiLatent.Aborts", 1));
    CHECK(world.Status(latentBrain, ScriptNodeName) == BtTaskStatus::Aborting);
    CHECK(world.OnScript<BtScriptTask>(latentNode,
                                       [](BtScriptTask& task) noexcept { task.FinishAbort(); }));
    world.Frames(1);
    CHECK(world.NodeObjectCount(latentBrain) == 0);

    world.Frames(3);
    CHECK(world.Status(onlyBrain, ScriptNodeName) == BtTaskStatus::Active);
    CHECK(world.IntIs(world.NodeObject(onlyBrain), "AiOnly.Ai", 0));
    CHECK(logs.Contains(AiOnlyText));
    CHECK(logs.Warnings() == 1);
}

// 재정의 안 `base.ReceiveExecute`는 C++ 빈 본문을 부를 뿐이다 — 스크립트의 FinishExecute(true)가
// 결과다(AID98).
TEST(BtScript_BaseCallKeepsResult) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    ScriptTree tree(scene, 1, TaskProgram.ClassId("Based"), ScriptShape::Sequence);
    REQUIRE(tree.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "Based.Runs", 1));
    CHECK(logs.Warnings() == 0);
}

// 메시지로 끝내기: SetFinishOnMessageWithId는 그 요청 id만, SetFinishOnMessage는 아무 요청이다
// (UE RequestID −1).
TEST(BtScript_MessageFinish) {
    Logs logs;
    ai_bt_test::TreeEnv idScene;
    ai_bt_test::TreeEnv anyScene;
    REQUIRE(idScene.registered);
    REQUIRE(anyScene.registered);
    ScriptTree byId(idScene, 1, TaskProgram.ClassId("Waiter"), ScriptShape::Sequence);
    ScriptTree byName(anyScene, 1, TaskProgram.ClassId("Waiter"), ScriptShape::Sequence);
    REQUIRE(byId.ready);
    REQUIRE(byName.ready);
    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const Name done = world.Intern(MessageName);
    REQUIRE(!done.IsNone());
    const ObjectHandle idBrain = world.ActorBrain();
    const ObjectHandle anyBrain = world.ActorBrain();
    REQUIRE(world.StartTree(idBrain, byId.set));
    REQUIRE(world.StartTree(anyBrain, byName.set));
    REQUIRE(world.RunUntil([&] {
        return world.Status(idBrain, ScriptNodeName) == BtTaskStatus::Active &&
               world.Status(anyBrain, ScriptNodeName) == BtTaskStatus::Active;
    }));
    CHECK(world.IntIs(world.NodeObject(idBrain), "Waiter.Runs", 1));
    CHECK(world.OnScript<BtScriptTask>(world.NodeObject(idBrain), [&](BtScriptTask& task) noexcept {
        task.SetFinishOnMessageWithId(MessageName, WaitedRequest);
    }));
    CHECK(world.OnScript<BtScriptTask>(world.NodeObject(anyBrain), [](BtScriptTask& task) noexcept {
        task.SetFinishOnMessage(MessageName);
    }));

    // 다른 요청 id는 끝내지 않는다.
    SendAiMessage(*world.world, idBrain,
                  AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(OtherRequest)));
    SendAiMessage(*world.world, anyBrain,
                  AiMessage(done, ObjectHandle{}, AiRequestId::FromValue(AnyRequest)));
    world.Frames(2);
    CHECK(world.Status(idBrain, ScriptNodeName) == BtTaskStatus::Active);
    CHECK(NextRuns(anyScene) == 1);

    SendAiMessage(*world.world, idBrain,
                  AiMessage(done, ObjectHandle{},
                            AiRequestId::FromValue(static_cast<uint32>(WaitedRequest))));
    REQUIRE(world.RunUntil([&] { return NextRuns(idScene) == 1; }));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 하위 트리: 내릴 때 보관하고 다시 들어가면 같은 객체를 되살린다(필드 유지·문맥 다시 채움 — 자기
// instance로 IsTaskExecuting 참). 정지는 한 번만 파괴한다(보관 사본 정리 — AID96).
TEST(BtScript_SubtreeKeepsObject) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Root(selector) [Run(→ Sub)] — Looped. Sub: SubRoot(sequence) [Script(Looper), Hold].
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub);
    const ObjectHandle script = scene.Node<BtTaskScriptNode>(sub, ScriptNodeName);
    REQUIRE(!script.IsNull());
    scene.Get<BtTaskScriptNode>(script)->scriptClass =
        ClassRef<BtScriptTask>(TaskProgram.ClassId("Looper"));
    REQUIRE(scene.SetRoot(main, root));
    REQUIRE(scene.AddChild(root, run));
    REQUIRE(scene.SetSubtree(run, sub));
    REQUIRE(scene.SetRoot(sub, subRoot));
    REQUIRE(scene.AddChild(subRoot, script));
    REQUIRE(scene.AddChild(subRoot, MakeTask(scene, sub, HoldName, ai_fixture::TestNotifyTick)));
    scene.control.For(HoldName).result = BtNodeResult::InProgress;
    scene.control.For(HoldName).finishOnTick = true;
    auto built = scene.Build(main);
    REQUIRE(built);

    ScriptBtWorld world(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::Looped));
    REQUIRE(world.RunUntil([&] { return !world.NodeObject(brain).IsNull(); }));
    const ObjectHandle node = world.NodeObject(brain);
    REQUIRE(world.RunUntil([&] {
        auto runs = world.ReadInt(node, "Looper.Runs");
        return runs && runs.Value() >= SubtreeEntries;
    }));
    CHECK(world.NodeObject(brain) == node);
    CHECK(world.NodeObjectCount(brain) == 1);
    auto runs = world.ReadInt(node, "Looper.Runs");
    REQUIRE(runs);
    CHECK(world.IntIs(node, "Looper.Seen", runs.Value()));

    // Hold가 멈추면 하위 트리가 stack에 남는다 — 정지가 파괴한다.
    scene.control.For(HoldName).finishOnTick = false;
    world.Frames(SettleFrames);
    CHECK(world.StackSize(brain) == 2);
    world.StopTree(brain);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(node));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 만들기 실패: 등록되지 않은 클래스와 스크립트 session이 없는 World는 Error 뒤 task 실패다(AID91).
TEST(BtScript_CreateFailureFails) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    ai_bt_test::TreeEnv bareScene;
    REQUIRE(scene.registered);
    REQUIRE(bareScene.registered);
    ScriptTree missing(scene, 1, MissingScriptClass, ScriptShape::Selector);
    ScriptTree quick(bareScene, 1, TaskProgram.ClassId("Quick"), ScriptShape::Selector);
    REQUIRE(missing.ready);
    REQUIRE(quick.ready);
    ScriptBtWorld world(TaskProgram);
    ScriptBtWorld bare(TaskProgram);
    REQUIRE(world.prepared);
    REQUIRE(bare.prepared);
    REQUIRE(world.Start());
    REQUIRE(bare.Start(false));

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, missing.set));
    REQUIRE(world.RunUntil([&] { return NextRuns(scene) == 1; }));
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(logs.Contains(CreateFailedText));
    CHECK(logs.Errors() == 1);

    const ObjectHandle bareBrain = bare.ActorBrain();
    REQUIRE(bare.StartTree(bareBrain, quick.set));
    REQUIRE(bare.RunUntil([&] { return NextRuns(bareScene) == 1; }));
    CHECK(bare.NodeObjectCount(bareBrain) == 0);
    CHECK(logs.Errors() == 2);
}

} // namespace bt_script_node_tests_file
