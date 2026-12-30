#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.h>
#include <Ai/BehaviorTree/Script/BtScriptService.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptService.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// Sparks 스크립트 service 시험이다(Docs/Design/AiRuntime 14.8절·14.11절 AI7b): template 검사,
// 통지와 tick 간격, 탐색 시작 tick, tick·탐색 시작을 구현하지 않은 service의 건너뛰기, AI 버전.
// 트리는 Sequence [Branch(sequence, 스크립트 service) [Main], Next]이고 Main은 시험이 끝낼 때까지,
// Next는 늘 실행 중이다. 탐색 시작은 composite에 붙은 service에만 오고, 뿌리에 붙이면 시작할 때
// 두 번 오므로 가운데 composite에 붙인다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_service_tests_file {

namespace {

constexpr StringView WatchName = "Watch";
constexpr StringView MainName = "Main";
constexpr StringView NextName = "Next";
// tick 간격 시험 값(초)이다 — frame 1/60 s의 2.4배라 3 frame마다 한 번이다.
constexpr float TickEvery = 0.04f;
constexpr float ThreeFrames = static_cast<float>(3.0 * Frame);
// 시험이 도는 동안 tick이 오지 않는 간격이다.
constexpr float LongInterval = 100.0f;
constexpr float Deviation = 0.01f;
constexpr int SettleFrames = 10;
// Smart.Ai의 자릿수다: 탐색 시작 10, 켜짐 100, 꺼짐 1000, tick 1.
constexpr int64 SmartStarted = 110;
constexpr int64 SmartStopped = 1000;

constexpr StringView WatchText = R"(// 모든 통지를 센다. First는 첫 tick의 지난 시간이다.
class Scout : BtScriptService {
    var Ticks: int = 0;
    var Searches: int = 0;
    var On: int = 0;
    var Off: int = 0;
    var Active: int = 0;
    var SearchActive: int = 0;
    var First: float32 = 5.0;
    var Last: float32 = 5.0;

    override fn ReceiveTick(_: Actor?, deltaSeconds: float32) {
        if (Ticks == 0) {
            First = deltaSeconds;
        }
        Ticks = Ticks + 1;
        Last = deltaSeconds;
        if (IsServiceActive()) {
            Active = Active + 1;
        }
    }

    override fn ReceiveSearchStart(_: Actor?) {
        Searches = Searches + 1;
        if (IsServiceActive()) {
            SearchActive = SearchActive + 1;
        }
    }

    override fn ReceiveActivation(_: Actor?) {
        On = On + 1;
    }

    override fn ReceiveDeactivation(_: Actor?) {
        Off = Off + 1;
    }
}

// tick도 탐색 시작도 구현하지 않는다.
class Quiet : BtScriptService {
    var On: int = 0;

    override fn ReceiveActivation(_: Actor?) {
        On = On + 1;
    }
}

class Smart : BtScriptService {
    var Ai: int = 0;
    var Plain: int = 0;

    override fn ReceiveTickAi(_: AiController?, _: Pawn?, _: float32) {
        Ai = Ai + 1;
    }

    override fn ReceiveTick(_: Actor?, _: float32) {
        Plain = Plain + 1;
    }

    override fn ReceiveSearchStartAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 10;
    }

    override fn ReceiveActivationAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 100;
    }

    override fn ReceiveDeactivationAi(_: AiController?, _: Pawn?) {
        Ai = Ai + 1000;
    }
}
)";

constexpr StringView WatchNames[] = {
    "Scout",      "Scout.Ticks",  "Scout.Searches",     "Scout.On",
    "Scout.Off",  "Scout.Active", "Scout.SearchActive", "Scout.First",
    "Scout.Last", "Quiet",        "Quiet.On",           "Smart",
    "Smart.Ai",   "Smart.Plain",
};

constexpr ScriptProgram WatchProgram{WatchText, WatchNames};

struct WatchTree {
    WatchTree(ai_bt_test::TreeEnv& scene, uint64 treeId, TypeId scriptClass, float interval,
              float deviation = 0.0f, bool tickOnSearch = false) noexcept {
        const ObjectHandle tree = scene.Tree(treeId);
        const ObjectHandle root = scene.Node<BtSequence>(tree);
        const ObjectHandle branch = scene.Node<BtSequence>(tree);
        const ObjectHandle main = MakeTask(scene, tree, MainName, ai_fixture::TestNotifyTick);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        const ObjectHandle watch = scene.Node<BtServiceScriptNode>(tree, WatchName);
        if (BtServiceScriptNode* data = scene.Get<BtServiceScriptNode>(watch); data != nullptr) {
            data->scriptClass = ClassRef<BtScriptService>(scriptClass);
            data->interval = interval;
            data->randomDeviation = deviation;
            data->callTickOnSearchStart = tickOnSearch;
        }

        scene.control.For(MainName).result = BtNodeResult::InProgress;
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        if (!scene.SetRoot(tree, root) || !scene.AddChild(root, branch) ||
            !scene.AddChild(branch, main) || !scene.AddChild(root, next) ||
            !scene.AddService<BtCompositeNode>(branch, watch)) {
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

// brain의 난수 상태를 다시 시작하고 상태를 준다.
RandomStreamState ReseedBrain(ScriptBtWorld& world, ObjectHandle brain) noexcept {
    auto state =
        world.world->With<BehaviorTreeComponent>(brain, [](BehaviorTreeComponent& value) noexcept {
            value.Random().Seed(FirstSeed);
            return value.Random().GetState();
        });
    return state ? state.Value() : RandomStreamState{};
}

RandomStreamState BrainRandom(ScriptBtWorld& world, ObjectHandle brain) noexcept {
    auto state = world.world->With<BehaviorTreeComponent>(
        brain, [](BehaviorTreeComponent& value) noexcept { return value.Random().GetState(); });
    return state ? state.Value() : RandomStreamState{};
}

} // namespace

// 클래스 null과 기반 자신은 template 때 거부한다. 만들지 못한 service는 Error 뒤 아무 일도 하지
// 않고 Main은 돈다(AID91).
TEST(BtScriptService_ClassFailures) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    CHECK(!WatchTree(scene, 1, TypeId{}, TickEvery).ready);
    CHECK(logs.Contains("Behavior tree script node Watch has no script class"));
    CHECK(!WatchTree(scene, 2, TypeIdOf<BtScriptService>(), TickEvery).ready);
    CHECK(logs.Contains(
        "Behavior tree script node Watch must use a Sparks class derived from BtScriptService"));
    const usize errors = logs.Errors();

    WatchTree tree(scene, 3, MissingScriptClass, TickEvery);
    REQUIRE(tree.ready);
    ScriptBtWorld world(WatchProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    world.Frames(SettleFrames);
    CHECK(world.Status(brain, MainName) == BtTaskStatus::Active);
    CHECK(world.NodeObjectCount(brain) == 0);
    CHECK(logs.Contains("could not create script node Watch"));
    CHECK(logs.Errors() == errors + 1);
}

// 탐색 시작(켜지기 전)과 켜짐이 한 번씩 오고, 간격마다 지난 시간으로 tick하며, Main이 끝나면
// 꺼짐이 한 번 오고 tick이 멈춘다.
TEST(BtScriptService_RunsWhileBranchRuns) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    WatchTree tree(scene, 1, WatchProgram.ClassId("Scout"), TickEvery);
    REQUIRE(tree.ready);
    ScriptBtWorld world(WatchProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil(
        [&] { return world.IntAtLeast(world.NodeObject(brain), "Scout.Ticks", 2); }));
    const ObjectHandle watch = world.NodeObject(brain);
    CHECK(world.IntIs(watch, "Scout.Ticks", 2));
    CHECK(world.IntIs(watch, "Scout.Active", 2));
    CHECK(world.FloatNear(watch, "Scout.Last", ThreeFrames));
    CHECK(world.IntIs(watch, "Scout.Searches", 1));
    CHECK(world.IntIs(watch, "Scout.SearchActive", 0));
    CHECK(world.IntIs(watch, "Scout.On", 1));
    CHECK(world.IntIs(watch, "Scout.Off", 0));
    CHECK(world.OnScript<BtScriptService>(
        watch, [](BtScriptService& script) noexcept { CHECK(script.IsServiceActive()); }));

    scene.control.For(MainName).finishOnTick = true;
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    auto ticks = world.ReadInt(watch, "Scout.Ticks");
    REQUIRE(ticks);
    world.Frames(SettleFrames);
    CHECK(world.IntIs(watch, "Scout.Ticks", ticks.Value()));
    CHECK(world.IntIs(watch, "Scout.Off", 1));
    CHECK(world.IntIs(watch, "Scout.Searches", 1));
    CHECK(world.OnScript<BtScriptService>(
        watch, [](BtScriptService& script) noexcept { CHECK(!script.IsServiceActive()); }));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// callTickOnSearchStart: 탐색이 들어올 때 지난 시간 0으로 한 번 tick한다.
TEST(BtScriptService_TickOnSearchStart) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    WatchTree tree(scene, 1, WatchProgram.ClassId("Scout"), LongInterval, 0.0f, true);
    REQUIRE(tree.ready);
    ScriptBtWorld world(WatchProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, MainName) == 1; }));
    world.Frames(SettleFrames);
    const ObjectHandle watch = world.NodeObject(brain);
    CHECK(world.IntIs(watch, "Scout.Ticks", 1));
    CHECK(world.IntIs(watch, "Scout.Active", 0));
    CHECK(world.FloatNear(watch, "Scout.First", 0.0f));
    CHECK(logs.Warnings() == 0);
}

// tick도 탐색 시작도 구현하지 않은 service는 간격을 정하지 않는다(난수를 쓰지 않는다 — UE는 표지로
// 건너뛴다). 구현한 service는 편차 난수를 쓴다.
TEST(BtScriptService_QuietDrawsNoRandom) {
    Logs logs;
    ai_bt_test::TreeEnv quietScene;
    ai_bt_test::TreeEnv scoutScene;
    REQUIRE(quietScene.registered);
    REQUIRE(scoutScene.registered);
    WatchTree quiet(quietScene, 1, WatchProgram.ClassId("Quiet"), TickEvery, Deviation, true);
    WatchTree tree(scoutScene, 1, WatchProgram.ClassId("Scout"), TickEvery, Deviation);
    REQUIRE(quiet.ready);
    REQUIRE(tree.ready);
    ScriptBtWorld world(WatchProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle quietBrain = world.ActorBrain();
    const ObjectHandle scoutBrain = world.ActorBrain();
    const RandomStreamState quietSeed = ReseedBrain(world, quietBrain);
    const RandomStreamState scoutSeed = ReseedBrain(world, scoutBrain);
    REQUIRE(world.StartTree(quietBrain, quiet.set));
    REQUIRE(world.StartTree(scoutBrain, tree.set));
    REQUIRE(world.RunUntil([&] {
        return ExecuteRuns(quietScene, MainName) == 1 && ExecuteRuns(scoutScene, MainName) == 1;
    }));
    world.Frames(SettleFrames);
    CHECK(world.IntIs(world.NodeObject(quietBrain), "Quiet.On", 1));
    CHECK(BrainRandom(world, quietBrain) == quietSeed);
    CHECK(!(BrainRandom(world, scoutBrain) == scoutSeed));
    CHECK(logs.Warnings() == 0);
}

// 주인이 AiController면 AI 버전(tick·탐색 시작·켜짐·꺼짐)이다. AI 버전만 있는 통지는 일반 Actor
// 주인에게 오지 않고 Warning이 한 번이다.
TEST(BtScriptService_AiVersion) {
    Logs logs;
    ai_bt_test::TreeEnv aiScene;
    ai_bt_test::TreeEnv plainScene;
    REQUIRE(aiScene.registered);
    REQUIRE(plainScene.registered);
    WatchTree ai(aiScene, 1, WatchProgram.ClassId("Smart"), LongInterval, 0.0f, true);
    WatchTree tree(plainScene, 1, WatchProgram.ClassId("Smart"), LongInterval, 0.0f, true);
    REQUIRE(ai.ready);
    REQUIRE(tree.ready);
    ScriptBtWorld world(WatchProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());

    const ObjectHandle aiBrain = world.ControllerBrain();
    const ObjectHandle plainBrain = world.ActorBrain();
    REQUIRE(!aiBrain.IsNull());
    REQUIRE(world.StartTree(aiBrain, ai.set));
    REQUIRE(world.StartTree(plainBrain, tree.set));
    REQUIRE(world.RunUntil([&] {
        return ExecuteRuns(aiScene, MainName) == 1 && ExecuteRuns(plainScene, MainName) == 1;
    }));
    const ObjectHandle aiWatch = world.NodeObject(aiBrain);
    const ObjectHandle plainWatch = world.NodeObject(plainBrain);
    CHECK(world.IntIs(aiWatch, "Smart.Ai", SmartStarted + 1));
    CHECK(world.IntIs(plainWatch, "Smart.Plain", 1));

    aiScene.control.For(MainName).finishOnTick = true;
    plainScene.control.For(MainName).finishOnTick = true;
    REQUIRE(world.RunUntil([&] {
        return ExecuteRuns(aiScene, NextName) == 1 && ExecuteRuns(plainScene, NextName) == 1;
    }));
    CHECK(world.IntIs(aiWatch, "Smart.Ai", SmartStarted + 1 + SmartStopped));
    CHECK(world.IntIs(aiWatch, "Smart.Plain", 0));
    CHECK(world.IntIs(plainWatch, "Smart.Ai", 0));
    CHECK(world.IntIs(plainWatch, "Smart.Plain", 1));
    CHECK(logs.Contains("implements only the AI version of ReceiveSearchStart"));
    CHECK(logs.Warnings() == 1);
}

} // namespace bt_script_service_tests_file
