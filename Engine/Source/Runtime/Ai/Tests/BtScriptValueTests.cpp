#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceScriptNode.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Base/InitializerList.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagTypes.h>
#include <TestSupport/Test.h>

// 스크립트 노드의 노드별 값 시험이다(Docs/Design/AiRuntime 14.9절 AI7c1): 첫 재정의 호출 전에 쓰기,
// instance마다의 값, 맞지 않는 멤버, 되살린 하위 트리, decorator와 service.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_value_tests_file {

namespace {

using ValueType = PropertyBagPropertyType;

constexpr StringView ValueNodeName = "Script";
constexpr StringView GateName = "Gate";
constexpr StringView ScoutName = "Scout";
constexpr StringView NextName = "Next";
constexpr StringView HoldName = "Hold";
// 노드별 값과, 스크립트가 선언한 기본값이다.
constexpr int64 GivenSteps = 7;
constexpr int64 DefaultSteps = 2;
constexpr float GivenSpeed = 2.5f;
constexpr int64 OtherSteps = 11;
constexpr int64 SubtreeEntries = 3;

// Seen은 첫 실행이 본 값이다. Base의 필드도 값을 받는다.
constexpr StringView ValueText = R"(open class Walker : BtScriptTask {
    @edit var Speed: float32 = 1.0;
}

class Patrol : Walker {
    @edit var Steps: int = 2;
    @edit var Label: string = "none";
    var Seen: int = 0;
    var Named: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        Seen = Steps;
        if (Label == "go") {
            Named = Named + 1;
        }
        Steps = Steps + 1;
        FinishExecute(true);
    }
}

class Limit : BtScriptDecorator {
    @edit var Open: bool = false;

    override fn PerformConditionCheck(_: Actor?): Result<bool> {
        return Open;
    }
}

class Scout : BtScriptService {
    @edit var Step: int = 1;
    var Total: int = 0;

    override fn ReceiveActivation(_: Actor?) {
        Total = Total + Step;
    }
}
)";

constexpr StringView ValueNames[] = {
    "Walker",       "Walker.Speed", "Patrol",     "Patrol.Steps", "Patrol.Label", "Patrol.Seen",
    "Patrol.Named", "Limit",        "Limit.Open", "Scout",        "Scout.Step",   "Scout.Total",
};

constexpr ScriptProgram ValueProgram{ValueText, ValueNames};

bool GiveInt(ai_bt_test::TreeEnv& scene, PropertyBag& values, StringView name,
             int64 value) noexcept {
    return AddMember(scene, values, name, ValueType::Int64) && values.SetInt64(name, value).IsOk();
}

// [스크립트 task "Script"(Patrol), "Next"(늘 실행 중)] Sequence다. 값은 Build 전에 준다.
struct PatrolTree {
    explicit PatrolTree(ai_bt_test::TreeEnv& used) noexcept : scene(used), tree(used.Tree(1)) {
        const ObjectHandle root = scene.Node<BtSequence>(tree);
        script = scene.Node<BtTaskScriptNode>(tree, ValueNodeName);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        BtTaskScriptNode* const data = scene.Get<BtTaskScriptNode>(script);
        ready = data != nullptr && scene.SetRoot(tree, root) && scene.AddChild(root, script) &&
                scene.AddChild(root, next);
        if (ready) {
            data->scriptClass = ClassRef<BtScriptTask>(ValueProgram.ClassId("Patrol"));
        }
    }

    PropertyBag& Values() noexcept {
        return scene.Get<BtTaskScriptNode>(script)->scriptValues;
    }

    bool Build() noexcept {
        auto built = scene.Build(tree);
        if (!built) {
            return FailWith("build", ErrorCodeName(built.Error()));
        }

        set = built.Value();
        return true;
    }

    ai_bt_test::TreeEnv& scene;
    ObjectHandle tree;
    ObjectHandle script;
    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

// brain의 트리를 시작해 Next까지 가고 스크립트 객체를 돌려준다(실패면 null).
ObjectHandle RunPatrol(ScriptBtWorld& world, const PatrolTree& tree, usize runs) noexcept {
    const ObjectHandle brain = world.ActorBrain();
    if (brain.IsNull() || !world.StartTree(brain, tree.set) ||
        !world.RunUntil([&] { return ExecuteRuns(tree.scene, NextName) == runs; })) {
        FailWith("run", "the script task did not finish");
        return {};
    }

    return world.NodeObject(brain);
}

} // namespace

// 첫 재정의 호출이 노드별 값을 본다. 기반 클래스의 필드도 받고, 값을 주지 않은 필드는 선언한
// 기본값이다. 같은 template의 두 component는 저마다 값을 받는다.
TEST(BtScriptValues_VisibleInFirstCall) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    PatrolTree tree(scene);
    REQUIRE(tree.ready);
    REQUIRE(GiveInt(scene, tree.Values(), "Steps", GivenSteps));
    REQUIRE(AddMember(scene, tree.Values(), "Speed", ValueType::Float32));
    REQUIRE(tree.Values().SetFloat64("Speed", GivenSpeed));
    REQUIRE(tree.Build());

    // template은 사본을 쥔다 — 뒤에 에셋을 고쳐도 그대로다.
    REQUIRE(tree.Values().SetInt64("Steps", OtherSteps));

    ScriptBtWorld world(ValueProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle first = RunPatrol(world, tree, 1);
    const ObjectHandle second = RunPatrol(world, tree, 2);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    CHECK(first != second);
    for (const ObjectHandle node : {first, second}) {
        CHECK(world.IntIs(node, "Patrol.Seen", GivenSteps));
        CHECK(world.IntIs(node, "Patrol.Steps", GivenSteps + 1));
        CHECK(world.IntIs(node, "Patrol.Named", 0));
        CHECK(world.FloatNear(node, "Walker.Speed", GivenSpeed));
    }

    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// 없는 필드·대소문자가 다른 이름·다른 종류는 멤버마다 Error 뒤 건너뛰고, 나머지 값은 쓰며 노드는
// 돈다(AID108).
TEST(BtScriptValues_SkipsMismatched) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    PatrolTree tree(scene);
    REQUIRE(tree.ready);
    PropertyBag& values = tree.Values();
    REQUIRE(GiveInt(scene, values, "Missing", 1));
    REQUIRE(GiveInt(scene, values, "steps", GivenSteps));
    REQUIRE(AddMember(scene, values, "Speed", ValueType::Float64));
    REQUIRE(values.SetFloat64("Speed", GivenSpeed));
    REQUIRE(AddMember(scene, values, "Label", ValueType::String));
    REQUIRE(values.SetString("Label", "go"));
    REQUIRE(tree.Build());

    ScriptBtWorld world(ValueProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle node = RunPatrol(world, tree, 1);
    REQUIRE(!node.IsNull());
    CHECK(logs.Contains("Behavior tree script node Script could not set Missing (NotFound)"));
    CHECK(logs.Contains("Behavior tree script node Script could not set steps (NotFound)"));
    CHECK(logs.Contains("Behavior tree script node Script could not set Speed (TypeMismatch)"));
    CHECK(logs.Errors() == 3);
    // Warnings()는 Warning 이상을 센다 — Error 셋 말고는 없다.
    CHECK(logs.Warnings() == 3);
    CHECK(world.IntIs(node, "Patrol.Seen", DefaultSteps));
    CHECK(world.IntIs(node, "Patrol.Named", 1));
    CHECK(world.FloatNear(node, "Walker.Speed", 1.0f));
}

// 되살린 하위 트리의 객체에는 다시 쓰지 않는다 — 스크립트가 바꾼 값이 이어진다.
TEST(BtScriptValues_RestoredSubtreeKeeps) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Main: Selector [Run(→ Sub)] — Looped. Sub: Sequence [Script(Patrol), Hold].
    const ObjectHandle main = scene.Tree(1);
    const ObjectHandle sub = scene.Tree(2);
    const ObjectHandle root = scene.Node<BtSelector>(main);
    const ObjectHandle run = scene.Node<BtTaskRunBehavior>(main);
    const ObjectHandle subRoot = scene.Node<BtSequence>(sub);
    const ObjectHandle script = scene.Node<BtTaskScriptNode>(sub, ValueNodeName);
    REQUIRE(!script.IsNull());
    BtTaskScriptNode* const data = scene.Get<BtTaskScriptNode>(script);
    data->scriptClass = ClassRef<BtScriptTask>(ValueProgram.ClassId("Patrol"));
    REQUIRE(GiveInt(scene, data->scriptValues, "Steps", GivenSteps));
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

    ScriptBtWorld world(ValueProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, built.Value(), BtExecutionMode::Looped));
    REQUIRE(world.RunUntil([&] {
        auto steps = world.ReadInt(world.NodeObject(brain), "Patrol.Steps");
        return steps && steps.Value() == GivenSteps + SubtreeEntries;
    }));
    CHECK(world.IntIs(world.NodeObject(brain), "Patrol.Seen", GivenSteps + SubtreeEntries - 1));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

// decorator와 service도 값을 받는다: 조건이 값대로 참이고, 활성 통지가 값을 더한다.
TEST(BtScriptValues_DecoratorAndService) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);

    // Selector [Sequence(Scout) [Main(Gate)]].
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSelector>(tree);
    const ObjectHandle branch = scene.Node<BtSequence>(tree);
    const ObjectHandle main = MakeTask(scene, tree, "Main");
    const ObjectHandle gate = scene.Node<BtDecoratorScriptNode>(tree, GateName);
    const ObjectHandle scout = scene.Node<BtServiceScriptNode>(tree, ScoutName);
    scene.control.For("Main").result = BtNodeResult::InProgress;
    REQUIRE(scene.SetRoot(tree, root));
    REQUIRE(scene.AddChild(root, branch));
    REQUIRE(scene.AddChild(branch, main));
    REQUIRE(scene.AddDecorator<BtTaskNode>(main, gate));
    REQUIRE(scene.AddService<BtCompositeNode>(branch, scout));

    BtDecoratorScriptNode* const gateData = scene.Get<BtDecoratorScriptNode>(gate);
    gateData->scriptClass = ClassRef<BtScriptDecorator>(ValueProgram.ClassId("Limit"));
    REQUIRE(AddMember(scene, gateData->scriptValues, "Open", ValueType::Bool));
    REQUIRE(gateData->scriptValues.SetBool("Open", true));
    BtServiceScriptNode* const scoutData = scene.Get<BtServiceScriptNode>(scout);
    scoutData->scriptClass = ClassRef<BtScriptService>(ValueProgram.ClassId("Scout"));
    REQUIRE(GiveInt(scene, scoutData->scriptValues, "Step", OtherSteps));
    auto built = scene.Build(tree);
    REQUIRE(built);

    ScriptBtWorld world(ValueProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, built.Value()));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, "Main") == 1; }));
    REQUIRE(world.NodeObjectCount(brain) == 2);

    // 두 객체의 순서는 정하지 않는다.
    int found = 0;
    static_cast<void>(
        world.world->With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& value) noexcept {
            for (const ObjectHandle node : value.ScriptNodeObjects()) {
                auto total = world.ReadInt(node, "Scout.Total");
                found += total && total.Value() == OtherSteps ? 1 : 0;
            }
        }));
    CHECK(found == 1);
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
}

} // namespace bt_script_value_tests_file
