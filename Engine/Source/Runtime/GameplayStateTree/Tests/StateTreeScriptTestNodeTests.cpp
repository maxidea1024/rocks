#include "StateTreeScriptTestSupport.h"

#include <GameplayStateTree/Script/StateTreeScriptConditionNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.h>
#include <GameplayStateTree/Script/StateTreeScriptConsiderationNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConsiderationNode.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.h>
#include <GameplayStateTree/Script/StateTreeScriptTestInstanceData.generated.h>

// 스크립트 condition·consideration·evaluator의 시험이다(Docs/Design/StateTree 13.10절, SR7b).
namespace rocks::test {

namespace state_tree_script_test_node_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using TestData = StateTreeScriptTestInstanceData;
using EvaluatorData = StateTreeScriptNodeInstanceData;

constexpr StringView ProgramText = R"(class IsHurt : StateTreeScriptCondition {
    var Health: int32 = 0;
    var Calls: int32 = 0;

    override fn ReceiveTestCondition(): Result<bool> {
        Calls = Calls + 1;
        if (Calls == 3) {
            Log.Warning("third evaluation");
        }

        if (Health < 0) {
            return Error.InvalidArgument;
        }

        return Health < 50;
    }
}

// 재정의가 없으면 거짓이다.
class Silent : StateTreeScriptCondition {
    var Health: int32 = 0;
}

// 필드 초기화를 Boom으로 바꿔 객체를 만들지 못한다(ScriptProgram::faulty).
class Unborn : StateTreeScriptCondition {
    var Health: int32 = 0;

    fn Boom() {
        Log.Info("boom");
        Assert(false, "unborn");
    }
}

class AtLeast : StateTreeScriptCondition {
    var Value: int32 = 0;
    var Goal: int32 = 0;

    override fn ReceiveTestCondition(): Result<bool> {
        return Value >= Goal;
    }
}

class Hunger : StateTreeScriptConsideration {
    var Percent: int32 = 0;

    override fn ReceiveGetScore(): Result<float32> {
        if (Percent < 0) {
            return Error.InvalidArgument;
        }

        return float32(Percent) / 100.0;
    }
}

class Sense : StateTreeScriptEvaluator {
    var Step: int32 = 1;
    var Count: int32 = 0;

    override fn ReceiveTreeStart() {
        Log.Warning("sense started");
        Count = 10;
    }

    override fn ReceiveTick(deltaSeconds: float32) {
        if (deltaSeconds > 0.01) {
            Count = Count + Step;
        }
    }

    override fn ReceiveTreeStop() {
        Log.Warning("sense stopped");
    }
}

// 시작한 수를 센다. Tick은 늘 실패한다.
class Counter : StateTreeScriptEvaluator {
    var Starts: int32 = 0;

    override fn ReceiveTreeStart() {
        Starts = Starts + 1;
    }

    // 자주 멈추면 VM이 객체를 격리한다. 한 번만 멈춘다.
    override fn ReceiveTick(_: float32) {
        Assert(Starts != 1, "broken evaluator");
    }
}
)";

constexpr StringView Names[] = {"IsHurt",        "Silent",        "AtLeast",        "Hunger",
                                "Sense",         "IsHurt.Health", "IsHurt.Calls",   "Silent.Health",
                                "AtLeast.Value", "AtLeast.Goal",  "Hunger.Percent", "Sense.Step",
                                "Sense.Count",   "Unborn",        "Unborn.Health",  "Counter",
                                "Counter.Starts"};
constexpr ScriptProgram Program{ProgramText, Names, "Unborn"};
constexpr int32 Hurt = 10;
constexpr int32 Healthy = 90;
constexpr int32 Unknown = -1;
constexpr int RepeatedTicks = 3;

// Root{A(condition), B}다. condition의 Health는 전역 Value에서 온다. B는 매 Tick A로 가려 한다.
struct HurtTree : ActorTree {
    explicit HurtTree(StringView className, int32 health) noexcept : ActorTree(TypeId{}) {
        const ObjectHandle a = Child(root, "A");
        const ObjectHandle b = Child(root, "B");
        const ObjectHandle node = scene.Node<StateTreeScriptConditionNode>(tree, "Hurt");
        condition = Get<StateTreeScriptConditionNode>(node);
        const Guid parameters = state_tree_parameter_test::AddGlobals(*this, health);
        ready = ready && condition != nullptr && scene.AddEnterCondition(a, node) &&
                !Task(a, "AT").IsNull() && !Task(b, "BT").IsNull() &&
                !Goto(b, StateTreeTransitionTrigger::OnTick, a).IsNull();
        if (!ready) {
            return;
        }

        const IntMember inputs[] = {{"Health", 0}};
        condition->scriptClass = ClassRef<StateTreeScriptCondition>(Program.ClassId(className));
        ready = MakeIntBag(*this, inputs, condition->instance.inputs) &&
                FeedScriptInput<TestData>(*this, parameters, condition->id, 0);
    }

    StateTreeScriptConditionNode* condition = nullptr;
};

// percent를 준 스크립트 점수와 0.5를 견줘 고른 상태다.
bool Picks(ScriptScene& scene, int32 percent, StringView path) noexcept {
    ActorTree tree(TypeId{});
    if (!tree.ready) {
        return false;
    }

    tree.Get<StateTreeState>(tree.root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    const ObjectHandle a = tree.Child(tree.root, "A");
    const ObjectHandle b = tree.Child(tree.root, "B");
    const ObjectHandle node =
        tree.scene.Node<StateTreeScriptConsiderationNode>(tree.tree, "Hunger");
    auto* const hunger = tree.Get<StateTreeScriptConsiderationNode>(node);
    const IntMember inputs[] = {{"Percent", percent}};
    if (hunger == nullptr || tree.Task(a, "AT").IsNull() || tree.Task(b, "BT").IsNull() ||
        tree.Consideration(b, "Half", 0.5f).IsNull() ||
        !tree.scene.Add(a, &StateTreeState::considerations, node) ||
        !MakeIntBag(tree, inputs, hunger->instance.inputs)) {
        return false;
    }

    hunger->scriptClass = ClassRef<StateTreeScriptConsideration>(Program.ClassId("Hunger"));
    ScriptRun run(tree.Build(), scene);
    return run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs(path);
}

} // namespace

// 평가마다 새 inputs로 부르고 객체는 실행 동안 하나다. 오류와 재정의 없음은 거짓이다.
TEST(StateTreeScriptCondition_Evaluates) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    {
        HurtTree tree("IsHurt", Hurt);
        REQUIRE(tree.ready);
        ScriptRun run(tree.Build(), scene);
        CHECK(run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs("Root.A"));
    }

    CHECK(logs.Warnings() == 0);
    {
        HurtTree tree("IsHurt", Healthy);
        REQUIRE(tree.ready);
        ScriptRun run(tree.Build(), scene);
        CHECK(run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs("Root.B"));
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.B") && logs.Warnings() == 0);
        REQUIRE(run.SetValue(tree, Hurt));
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.A"));
        const StringView expected[] = {"third evaluation"};
        CHECK(LoggedExactly(logs, expected));
    }

    Logs errors;
    {
        HurtTree tree("IsHurt", Unknown);
        REQUIRE(tree.ready);
        ScriptRun run(tree.Build(), scene);
        CHECK(run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs("Root.B"));
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.B"));
    }

    CHECK(errors.Errors() == 1);
    CHECK(errors.Contains("script node Hurt returned an error from ReceiveTestCondition"));

    HurtTree silent("Silent", Hurt);
    REQUIRE(silent.ready);
    ScriptRun run(silent.Build(), scene);
    CHECK(run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs("Root.B"));
    CHECK(errors.Errors() == 1);
}

// 객체를 만들지 못한 condition은 거짓이다. 클래스가 그대로인 동안 다시 만들지도, 다시 알리지도
// 않는다.
TEST(StateTreeScriptCondition_CreateFailure) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    HurtTree tree("Unborn", Hurt);
    REQUIRE(tree.ready);
    ScriptRun run(tree.Build(), scene);
    CHECK(run.Start() == StateTreeRunStatus::Running && run.exec.ActiveIs("Root.B"));
    const uint32 warnings = logs.Warnings();
    CHECK(CountLogs(logs, "could not create script node Hurt") == 1);
    run.Ticks(RepeatedTicks);
    CHECK(run.exec.ActiveIs("Root.B"));
    CHECK(logs.Warnings() == warnings);
}

// 점수가 상태를 고른다. 오류는 0이다.
TEST(StateTreeScriptConsideration_Scores) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    CHECK(Picks(scene, 90, "Root.A"));
    CHECK(Picks(scene, 10, "Root.B"));
    CHECK(logs.Warnings() == 0);
    CHECK(Picks(scene, Unknown, "Root.B"));
    CHECK(logs.Errors() == 1);
    CHECK(logs.Contains("returned an error from ReceiveGetScore"));
}

// evaluator의 outputs를 전환 condition이 읽는다.
TEST(StateTreeScriptEvaluator_Runs) {
    Logs logs;
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle a = tree.Child(tree.root, "A");
    const ObjectHandle b = tree.Child(tree.root, "B");
    REQUIRE(!tree.Task(a, "AT").IsNull() && !tree.Task(b, "BT").IsNull());

    const ObjectHandle evaluator =
        tree.scene.Node<StateTreeScriptEvaluatorNode>(tree.tree, "Sense");
    auto* const sense = tree.Get<StateTreeScriptEvaluatorNode>(evaluator);
    REQUIRE(sense != nullptr && tree.scene.Add(tree.tree, &StateTree::evaluators, evaluator));
    const IntMember steps[] = {{"Step", 2}};
    const IntMember counts[] = {{"Count", 0}};
    sense->scriptClass = ClassRef<StateTreeScriptEvaluator>(Program.ClassId("Sense"));
    REQUIRE(MakeIntBag(tree, steps, sense->instance.inputs));
    REQUIRE(MakeIntBag(tree, counts, sense->instance.outputs));

    const ObjectHandle transition = tree.Goto(a, StateTreeTransitionTrigger::OnTick, b);
    const ObjectHandle node = tree.scene.Node<StateTreeScriptConditionNode>(tree.tree, "Enough");
    auto* const enough = tree.Get<StateTreeScriptConditionNode>(node);
    REQUIRE(enough != nullptr && tree.scene.AddCondition(transition, node));
    const IntMember goal[] = {{"Value", 0}, {"Goal", 14}};
    enough->scriptClass = ClassRef<StateTreeScriptCondition>(Program.ClassId("AtLeast"));
    REQUIRE(MakeIntBag(tree, goal, enough->instance.inputs));
    const StateTreeBindingSegment value[] = {
        FieldSegment<TestData>(tree, "inputs"),
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(0))};
    REQUIRE(FeedFromOutput<EvaluatorData>(tree, sense->id, 0, enough->id,
                                          Span<const StateTreeBindingSegment>(value)));

    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    const ObjectHandle object = run.ObjectOf<EvaluatorData>(sense->id);
    CHECK(scene.IntIs(object, "Sense.Count", 10));
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.A") && scene.IntIs(object, "Sense.Count", 12));
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.B"));
    CHECK(run.exec.context.Stop() == StateTreeRunStatus::Stopped);
    const StringView expected[] = {"sense started", "sense stopped"};
    CHECK(LoggedExactly(logs, expected));
    scene.Frames(1);
    CHECK(!scene.Alive(object));
}

// 뿌리 상태가 끝나 전역 노드를 다시 시작해도 같은 객체다. 부르지 못한 재정의는 한 번 알리고 tree는
// 계속 돈다.
TEST(StateTreeScriptEvaluator_KeepsObjectAcrossRestart) {
    Logs logs;
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle probe = tree.Task(tree.root, "RT");
    const ObjectHandle node = tree.scene.Node<StateTreeScriptEvaluatorNode>(tree.tree, "Counter");
    auto* const counter = tree.Get<StateTreeScriptEvaluatorNode>(node);
    REQUIRE(!probe.IsNull() && counter != nullptr);
    REQUIRE(tree.scene.Add(tree.tree, &StateTree::evaluators, node));
    tree.Get<ProbeTask>(probe)->tickResult = StateTreeRunStatus::Succeeded;
    counter->scriptClass = ClassRef<StateTreeScriptEvaluator>(Program.ClassId("Counter"));

    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    const ObjectHandle object = run.ObjectOf<EvaluatorData>(counter->id);
    CHECK(scene.IntIs(object, "Counter.Starts", 1));
    run.Ticks(RepeatedTicks);
    CHECK(run.exec.ActiveIs("Root"));
    CHECK(run.ObjectOf<EvaluatorData>(counter->id) == object);
    CHECK(scene.IntIs(object, "Counter.Starts", 1 + RepeatedTicks));
    CHECK(CountLogs(logs, "script node Counter could not run ReceiveTick") == 1);
}

} // namespace state_tree_script_test_node_tests_file

} // namespace rocks::test
