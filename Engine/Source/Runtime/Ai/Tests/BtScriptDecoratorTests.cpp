#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// Sparks 스크립트 decorator 시험이다(Docs/Design/AiRuntime 14.7절·14.11절 AI7b): template 검사,
// 조건(참·거짓·실패·구현 없음·AI 버전), 관찰 tick의 중단 판정(Self·LowerPriority·None), 통지,
// 살아 있는 노드의 재정의 추가와 삭제. 트리는 Selector [Main(스크립트 decorator), Next]이고 Main과
// Next는 늘 실행 중으로 남는다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_decorator_tests_file {

namespace {

constexpr StringView GateName = "Gate";
constexpr StringView MainName = "Main";
constexpr StringView NextName = "Next";
// 바뀌지 않음을 지켜보는 frame 수다.
constexpr int SettleFrames = 5;

constexpr StringView GateText = R"(// 셋째 tick에 조건이 거짓이 된다.
class Closing : BtScriptDecorator {
    var Starts: int = 0;
    var Finishes: int = 0;
    var Aborted: int = 0;
    var Failed: int = 0;
    var On: int = 0;
    var Off: int = 0;
    var Ticks: int = 0;
    var Executing: int = 0;
    var Observing: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        return Ticks < 3;
    }

    override fn ReceiveExecutionStart(_: Actor?) {
        Starts = Starts + 1;
    }

    override fn ReceiveExecutionFinish(_: Actor?, result: BtNodeResult) {
        Finishes = Finishes + 1;
        if (result == BtNodeResult.Aborted) {
            Aborted = Aborted + 1;
        }
        if (result == BtNodeResult.Failed) {
            Failed = Failed + 1;
        }
    }

    override fn ReceiveObserverActivated(_: Actor?) {
        On = On + 1;
    }

    override fn ReceiveObserverDeactivated(_: Actor?) {
        Off = Off + 1;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        if (IsDecoratorExecutionActive()) {
            Executing = Executing + 1;
        }
        if (IsDecoratorObserverActive()) {
            Observing = Observing + 1;
        }
    }
}

// 셋째 tick에 조건이 참이 된다.
class Opening : BtScriptDecorator {
    var Starts: int = 0;
    var Finishes: int = 0;
    var Aborted: int = 0;
    var Failed: int = 0;
    var On: int = 0;
    var Off: int = 0;
    var Ticks: int = 0;
    var Executing: int = 0;
    var Observing: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        return Ticks >= 3;
    }

    override fn ReceiveExecutionStart(_: Actor?) {
        Starts = Starts + 1;
    }

    override fn ReceiveExecutionFinish(_: Actor?, result: BtNodeResult) {
        Finishes = Finishes + 1;
        if (result == BtNodeResult.Aborted) {
            Aborted = Aborted + 1;
        }
        if (result == BtNodeResult.Failed) {
            Failed = Failed + 1;
        }
    }

    override fn ReceiveObserverActivated(_: Actor?) {
        On = On + 1;
    }

    override fn ReceiveObserverDeactivated(_: Actor?) {
        Off = Off + 1;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        if (IsDecoratorExecutionActive()) {
            Executing = Executing + 1;
        }
        if (IsDecoratorObserverActive()) {
            Observing = Observing + 1;
        }
    }
}

// 조건이 없다(통지만).
class Silent : BtScriptDecorator {
    var Ticks: int = 0;

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
    }
}

// 조건이 실패한다. 셋째 tick부터 세 tick 동안만 성공(참)이다.
class Faulty : BtScriptDecorator {
    var Ticks: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        if (Ticks >= 3 && Ticks < 6) {
            return true;
        }
        return Error.Busy;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
    }
}

class Smart : BtScriptDecorator {
    var Ai: int = 0;
    var Plain: int = 0;

    override fn PerformConditionCheckAi(_: AiController?, _: Pawn?): Result<bool> {
        Ai = Ai + 1;
        return true;
    }

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        Plain = Plain + 1;
        return true;
    }
}

class AiOnly : BtScriptDecorator {
    var Ai: int = 0;

    override fn PerformConditionCheckAi(_: AiController?, _: Pawn?): Result<bool> {
        Ai = Ai + 1;
        return true;
    }
}
)";

constexpr StringView GateNames[] = {
    "Closing",    "Closing.Starts", "Closing.Finishes", "Closing.Aborted",   "Closing.Failed",
    "Closing.On", "Closing.Off",    "Closing.Ticks",    "Closing.Executing", "Closing.Observing",
    "Opening",    "Opening.Starts", "Opening.Finishes", "Opening.Aborted",   "Opening.Failed",
    "Opening.On", "Opening.Off",    "Opening.Ticks",    "Opening.Executing", "Opening.Observing",
    "Silent",     "Silent.Ticks",   "Faulty",           "Faulty.Ticks",      "Smart",
    "Smart.Ai",   "Smart.Plain",    "AiOnly",           "AiOnly.Ai",
};

constexpr ScriptProgram GateProgram{GateText, GateNames};

// 재정의를 더하고 빼는 두 판이다(R2).
constexpr StringView LaterText = R"(class Later : BtScriptDecorator {
    var Ticks: int = 0;

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
    }
}
)";

constexpr StringView LaterOpenText = R"(class Later : BtScriptDecorator {
    var Ticks: int = 0;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        return true;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
    }
}
)";

constexpr StringView LaterNames[] = {
    "Later",
    "Later.Ticks",
};

constexpr ScriptProgram LaterProgram{LaterText, LaterNames};

struct GateTree {
    GateTree(ai_bt_test::TreeEnv& scene, uint64 treeId, TypeId scriptClass, BtFlowAbortMode mode,
             bool inverse = false) noexcept {
        const ObjectHandle tree = scene.Tree(treeId);
        const ObjectHandle root = scene.Node<BtSelector>(tree);
        const ObjectHandle main = MakeTask(scene, tree, MainName);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        const ObjectHandle gate = scene.Node<BtDecoratorScriptNode>(tree, GateName);
        if (BtDecoratorScriptNode* data = scene.Get<BtDecoratorScriptNode>(gate); data != nullptr) {
            data->scriptClass = ClassRef<BtScriptDecorator>(scriptClass);
            data->flowAbortMode = mode;
            data->inverseCondition = inverse;
        }

        scene.control.For(MainName).result = BtNodeResult::InProgress;
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        if (!scene.SetRoot(tree, root) || !scene.AddChild(root, main) ||
            !scene.AddChild(root, next) || !scene.AddDecorator<BtTaskNode>(main, gate)) {
            return;
        }

        auto built = scene.Build(tree);
        ready = built.IsOk();
        if (ready) {
            set = built.Value();
        }
    }

    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

} // namespace

// 클래스 null과 기반 자신은 template 때 거부한다.
TEST(BtScriptDecorator_TemplateChecksClass) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    CHECK(!GateTree(scene, 1, TypeId{}, BtFlowAbortMode::None).ready);
    CHECK(logs.Contains("Behavior tree script node Gate has no script class"));
    CHECK(!GateTree(scene, 2, TypeIdOf<BtScriptDecorator>(), BtFlowAbortMode::None).ready);
    CHECK(logs.Contains(
        "Behavior tree script node Gate must use a Sparks class derived from BtScriptDecorator"));
    CHECK(GateTree(scene, 3, GateProgram.ClassId("Closing"), BtFlowAbortMode::None).ready);
}

// Self: 조건이 참인 동안 Main이 돌고, 관찰 tick에서 거짓이 되면 떠나 Next로 간다. 통지는 실행
// 시작·관찰 시작과 끝, 실행 끝(스스로 떠나므로 결과는 Failed)이 한 번씩이고, 떠난 뒤에는 tick하지
// 않는다.
TEST(BtScriptDecorator_SelfLeavesBranch) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    GateTree tree(scene, 1, GateProgram.ClassId("Closing"), BtFlowAbortMode::Self);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    const ObjectHandle gate = world.NodeObject(brain);
    CHECK(ExecuteRuns(scene, NextName) == 0);
    CHECK(world.IntIs(gate, "Closing.Starts", 1));
    CHECK(world.OnScript<BtScriptDecorator>(gate, [](BtScriptDecorator& script) noexcept {
        CHECK(script.IsDecoratorExecutionActive());
        CHECK(script.IsDecoratorObserverActive());
        CHECK(!script.OwnerActor().Handle().IsNull());
    }));

    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(ExecuteRuns(scene, MainName) == 1);
    CHECK(world.Status(brain, MainName) == BtTaskStatus::Inactive);
    CHECK(world.IntIs(gate, "Closing.On", 1));
    CHECK(world.IntIs(gate, "Closing.Off", 1));
    CHECK(world.IntIs(gate, "Closing.Finishes", 1));
    CHECK(world.IntIs(gate, "Closing.Failed", 1));
    CHECK(world.IntIs(gate, "Closing.Aborted", 0));
    auto ticks = world.ReadInt(gate, "Closing.Ticks");
    REQUIRE(ticks);
    CHECK(ticks.Value() >= 3);
    // 첫 tick은 Main을 시작하기 전에 온다.
    CHECK(world.IntIs(gate, "Closing.Executing", ticks.Value() - 1));
    CHECK(world.IntIs(gate, "Closing.Observing", ticks.Value()));

    world.Frames(SettleFrames);
    CHECK(world.IntIs(gate, "Closing.Ticks", ticks.Value()));
    CHECK(world.OnScript<BtScriptDecorator>(gate, [](BtScriptDecorator& script) noexcept {
        CHECK(!script.IsDecoratorExecutionActive());
        CHECK(!script.IsDecoratorObserverActive());
    }));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);

    world.StopTree(brain);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(!world.Alive(gate));
}

// LowerPriority: 조건이 거짓이라 Next가 도는 동안 관찰하고, 참이 되면 Next를 멈추고 Main으로 간다.
// 들어간 뒤에는 관찰하지 않는다. 반대로 Self만이면 들어가지 못한다.
TEST(BtScriptDecorator_LowerPriorityEntersBranch) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    ai_bt_test::TreeEnv selfScene;
    REQUIRE(scene.registered);
    REQUIRE(selfScene.registered);
    GateTree tree(scene, 1, GateProgram.ClassId("Opening"), BtFlowAbortMode::LowerPriority);
    GateTree selfTree(selfScene, 1, GateProgram.ClassId("Opening"), BtFlowAbortMode::Self);
    REQUIRE(selfTree.ready);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    const ObjectHandle selfBrain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.StartTree(selfBrain, selfTree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    const ObjectHandle gate = world.NodeObject(brain);
    CHECK(ExecuteRuns(scene, MainName) == 0);
    CHECK(world.IntIs(gate, "Opening.Starts", 0));
    CHECK(world.IntIs(gate, "Opening.On", 1));

    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    CHECK(world.Status(brain, NextName) == BtTaskStatus::Inactive);
    CHECK(world.IntIs(gate, "Opening.Starts", 1));
    CHECK(world.IntIs(gate, "Opening.Off", 1));
    CHECK(world.IntIs(gate, "Opening.Executing", 0));

    world.Frames(SettleFrames);
    CHECK(ExecuteRuns(scene, MainName) == 1);
    CHECK(ExecuteRuns(scene, NextName) == 1);
    CHECK(ExecuteRuns(selfScene, MainName) == 0);
    CHECK(world.IntIs(world.NodeObject(selfBrain), "Opening.Ticks", 0));
    CHECK(logs.Warnings() == 0);
}

// 중단 모드가 없으면 관찰하지 않는다. 조건 구현이 없으면 거짓이라 반전이 가지를 열고, 관찰 중이어도
// 떠나지 않는다(UE). 도는 동안 조건 구현이 없어진 decorator가 떠나지 않는 것은
// BtScriptDecorator_ReloadChangesOverride가 본다.
TEST(BtScriptDecorator_NoneAndSilent) {
    Logs logs;
    ai_bt_test::TreeEnv noneScene;
    ai_bt_test::TreeEnv shutScene;
    ai_bt_test::TreeEnv openScene;
    REQUIRE(noneScene.registered);
    REQUIRE(shutScene.registered);
    REQUIRE(openScene.registered);
    GateTree none(noneScene, 1, GateProgram.ClassId("Closing"), BtFlowAbortMode::None);
    GateTree shut(shutScene, 1, GateProgram.ClassId("Silent"), BtFlowAbortMode::None);
    GateTree tree(openScene, 1, GateProgram.ClassId("Silent"), BtFlowAbortMode::Self, true);
    REQUIRE(none.ready);
    REQUIRE(shut.ready);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle noneBrain = world.ActorBrain();
    const ObjectHandle shutBrain = world.ActorBrain();
    const ObjectHandle openBrain = world.ActorBrain();
    REQUIRE(world.StartTree(noneBrain, none.set));
    REQUIRE(world.StartTree(shutBrain, shut.set));
    REQUIRE(world.StartTree(openBrain, tree.set));
    REQUIRE(world.RunUntil([&] {
        return ExecuteRuns(noneScene, MainName) == 1 && ExecuteRuns(shutScene, NextName) == 1 &&
               ExecuteRuns(openScene, MainName) == 1;
    }));
    world.Frames(SettleFrames);
    const ObjectHandle noneGate = world.NodeObject(noneBrain);
    CHECK(world.IntIs(noneGate, "Closing.Ticks", 0));
    CHECK(world.IntIs(noneGate, "Closing.On", 0));
    CHECK(world.IntIs(noneGate, "Closing.Starts", 1));
    CHECK(ExecuteRuns(shutScene, MainName) == 0);
    CHECK(world.IntAtLeast(world.NodeObject(openBrain), "Silent.Ticks", SettleFrames));
    CHECK(world.Status(openBrain, MainName) == BtTaskStatus::Active);
    CHECK(ExecuteRuns(openScene, NextName) == 0);
    CHECK(logs.Warnings() == 0);
}

// 조건 실패(Error case)는 거짓이고 Error는 다음 성공까지 한 번이다(AID83).
TEST(BtScriptDecorator_ConditionErrorOncePerRun) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    GateTree tree(scene, 1, GateProgram.ClassId("Faulty"), BtFlowAbortMode::Both);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(logs.Contains("Behavior tree script decorator Gate condition failed (Busy)"));

    // 성공한 동안 Main이 돌고, 다시 실패하면 떠난다.
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    CHECK(logs.Errors() == 1);
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 2; }));
    world.Frames(SettleFrames);
    CHECK(ExecuteRuns(scene, MainName) == 1);
    CHECK(logs.Errors() == 2);
}

// 주인이 AiController면 AI 버전 조건이 먼저다. AI 버전만 있고 주인이 일반 Actor면 거짓이고 Warning
// 한 번이다(AID92).
TEST(BtScriptDecorator_AiVersion) {
    Logs logs;
    ai_bt_test::TreeEnv aiScene;
    ai_bt_test::TreeEnv plainScene;
    ai_bt_test::TreeEnv onlyScene;
    REQUIRE(aiScene.registered);
    REQUIRE(plainScene.registered);
    REQUIRE(onlyScene.registered);
    GateTree ai(aiScene, 1, GateProgram.ClassId("Smart"), BtFlowAbortMode::None);
    GateTree plain(plainScene, 1, GateProgram.ClassId("Smart"), BtFlowAbortMode::None);
    GateTree tree(onlyScene, 1, GateProgram.ClassId("AiOnly"), BtFlowAbortMode::LowerPriority);
    REQUIRE(ai.ready);
    REQUIRE(plain.ready);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle aiBrain = world.ControllerBrain();
    const ObjectHandle plainBrain = world.ActorBrain();
    const ObjectHandle onlyBrain = world.ActorBrain();
    REQUIRE(!aiBrain.IsNull());
    REQUIRE(world.StartTree(aiBrain, ai.set));
    REQUIRE(world.StartTree(plainBrain, plain.set));
    REQUIRE(world.StartTree(onlyBrain, tree.set));
    REQUIRE(world.RunUntil([&] {
        return ExecuteRuns(aiScene, MainName) == 1 && ExecuteRuns(plainScene, MainName) == 1 &&
               ExecuteRuns(onlyScene, NextName) == 1;
    }));
    CHECK(world.IntIs(world.NodeObject(aiBrain), "Smart.Ai", 1));
    CHECK(world.IntIs(world.NodeObject(aiBrain), "Smart.Plain", 0));
    CHECK(world.IntIs(world.NodeObject(plainBrain), "Smart.Ai", 0));
    CHECK(world.IntIs(world.NodeObject(plainBrain), "Smart.Plain", 1));

    world.Frames(SettleFrames);
    CHECK(ExecuteRuns(onlyScene, MainName) == 0);
    CHECK(world.IntIs(world.NodeObject(onlyBrain), "AiOnly.Ai", 0));
    CHECK(logs.Contains("Behavior tree script node Gate implements only the AI version of "
                        "PerformConditionCheck"));
    CHECK(logs.Warnings() == 1);
}

// 살아 있는 노드에 조건 재정의를 더하면 다음 tick부터 그 조건을 보고, 빼면 구현 없음이다(R2 —
// AID85).
TEST(BtScriptDecorator_ReloadChangesOverride) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    GateTree tree(scene, 1, LaterProgram.ClassId("Later"), BtFlowAbortMode::Both);
    REQUIRE(tree.ready);
    ScriptBtWorld world(LaterProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    world.Frames(SettleFrames);
    CHECK(ExecuteRuns(scene, MainName) == 0);
    const ObjectHandle gate = world.NodeObject(brain);

    REQUIRE(world.Reapply(LaterOpenText));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    CHECK(world.NodeObject(brain) == gate);

    // 조건 구현이 없어지면 관찰할 것이 없어 Main에 머문다.
    REQUIRE(world.Reapply(LaterText));
    world.Frames(SettleFrames);
    CHECK(world.Status(brain, MainName) == BtTaskStatus::Active);
    CHECK(ExecuteRuns(scene, NextName) == 1);
    CHECK(logs.Errors() == 0);
}

// 객체를 만들지 못하면 Error 뒤 조건이 거짓이다(AID91).
TEST(BtScriptDecorator_CreateFailureShuts) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    GateTree tree(scene, 1, MissingScriptClass, BtFlowAbortMode::LowerPriority);
    REQUIRE(tree.ready);
    ScriptBtWorld world(GateProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    world.Frames(SettleFrames);
    CHECK(ExecuteRuns(scene, MainName) == 0);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(logs.Contains("could not create script node Gate"));
    CHECK(logs.Errors() == 1);
}

} // namespace bt_script_decorator_tests_file
