#include "StateTreeScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <GameplayStateTree/Script/StateTreeScriptConsiderationNode.h>
#include <GameplayStateTree/Script/StateTreeScriptConsiderationNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConsideration.h>
#include <GameplayStateTree/Script/StateTreeScriptConsideration.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptConditionNode.h>
#include <GameplayStateTree/Script/StateTreeScriptDispatcher.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.generated.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluatorNode.h>
#include <GameplayStateTree/Script/StateTreeScriptListener.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Conditions/StateTreeCompareIntConditionInstanceData.generated.h>
#include <StateTree/Tests/StateTreeDelegateTestSupport.h>
#include <World/ScriptObjectPrepare.h>

// 스크립트가 부르는 노드 함수의 시험이다(Docs/Design/StateTree 13.8·13.10절, SR7c): event,
// 전환 요청, delegate, 부르기 전의 출력, 주인.
namespace rocks::test {

namespace state_tree_script_call_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using Trigger = StateTreeTransitionTrigger;
using LinkType = StateTreeTransitionType;
using NodeData = StateTreeScriptTaskInstanceData;

constexpr StringView ProgramText = R"(class Sender : StateTreeScriptTask {
    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        SendEvent(null);
        SendEvent(Tag("Game.Mode.Fight"));
    }
}

class Asker : StateTreeScriptTask {
    override fn ReceiveTick(_: float32) {
        RequestTransition("Go", StateTreeTransitionPriority.Normal);
    }
}

// 요청 셋 가운데 가장 급한 것이 이긴다.
class Hasty : StateTreeScriptTask {
    override fn ReceiveTick(_: float32) {
        RequestTransition("Go", StateTreeTransitionPriority.Low);
        RequestTransition("Now", StateTreeTransitionPriority.High);
        RequestTransition("Go", StateTreeTransitionPriority.Low);
    }
}

class Guide : StateTreeScriptEvaluator {
    override fn ReceiveTick(_: float32) {
        RequestTransition("Go", StateTreeTransitionPriority.High);
    }
}

class Wondering : StateTreeScriptCondition {
    override fn ReceiveTestCondition(): Result<bool> {
        RequestTransition("Go", StateTreeTransitionPriority.High);
        return false;
    }
}

// 아직 활성이 아닌 상태의 노드에서 부른다.
class Scout : StateTreeScriptCondition {
    override fn ReceiveTestCondition(): Result<bool> {
        SendEvent(Tag("Other"));
        return OwnerActor() != null;
    }
}

class Judge : StateTreeScriptConsideration {
    override fn ReceiveGetScore(): Result<float32> {
        if (OwnerActor() == null) {
            return 0.0;
        }

        SendEvent(Tag("Game.Mode"));
        return 1.0;
    }
}

class Talker : StateTreeScriptTask {
    override fn ReceiveTick(_: float32) {
        BroadcastDelegate("Silent");
        BroadcastDelegate("Ping");
    }
}

class Hearer : StateTreeScriptTask {
    override fn ReceiveDelegate(name: string) {
        if (name == "FromTalker") {
            Log.Warning("heard the talker");
            FinishTask(true);
        }
    }
}

// 기다린 뒤 출력을 바꾸고 곧바로 알린다.
class Reporter : StateTreeScriptTask {
    var Total: int32 = 0;

    async fn Work() {
        await NextTick();
        Total = 42;
        SendEvent(Tag("Other"));
    }

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        Launch(Work());
    }
}

// 들은 뒤 출력을 바꾼다.
class Counted : StateTreeScriptTask {
    var Total: int32 = 0;

    override fn ReceiveDelegate(_: string) {
        Total = 42;
    }
}

class Closer : StateTreeScriptTask {
    var Total: int32 = 0;

    async fn Work() {
        await NextTick();
        Total = 42;
        FinishTask(true);
    }

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        Launch(Work());
    }
}

class Looker : StateTreeScriptTask {
    var Found: int32 = 0;

    override fn ReceiveEnterState(_: StateTreeScriptTransition) {
        if (OwnerActor() != null) {
            Found = Found + 1;
        }

        if (OwnerController() != null) {
            Found = Found + 2;
        }
    }
}
)";

constexpr StringView Names[] = {
    "Sender",       "Asker",    "Hasty",  "Guide",   "Wondering",      "Talker",
    "Hearer",       "Reporter", "Closer", "Looker",  "Reporter.Total", "Closer.Total",
    "Looker.Found", "Scout",    "Judge",  "Counted", "Counted.Total"};
constexpr ScriptProgram Program{ProgramText, Names};
constexpr int SettleTicks = 3;
constexpr int32 ReportedTotal = 42;
// Looker.Found의 값이다.
constexpr int64 FoundActor = 1;
constexpr int64 FoundBoth = 3;

// table에 종류 type(GotoState면 target으로)의 이름표를 더한다.
bool AddLink(ExecScene& exec, Array<StateTreeScriptStateLink>& table, StringView name,
             LinkType type, ObjectHandle target = {}) noexcept {
    const StateTreeState* const state = exec.Get<StateTreeState>(target);
    return AddEntry(exec, table, name, [&](StateTreeScriptStateLink& entry) noexcept {
        entry.link.linkType = type;
        entry.link.id = state != nullptr ? state->id : Guid{};
    });
}

// Root{Group{First, Act[className], Shut(들어갈 수 없다), Open}, After}다. Act에서 시작한다.
struct LinkTree : ActorTree {
    explicit LinkTree(StringView className) noexcept : ActorTree(TypeId{}) {
        const ObjectHandle group = Child(root, "Group");
        first = Child(group, "First");
        act = Child(group, "Act");
        const ObjectHandle shut = Child(group, "Shut");
        const ObjectHandle open = Child(group, "Open");
        after = Child(root, "After");
        task = AddScriptTask(*this, act, Program, className);
        ready = ready && task != nullptr && !EnterCondition(shut, "No", false).IsNull();
        for (const ObjectHandle state : {first, shut, open, after}) {
            ready = ready && !Task(state, "T").IsNull();
        }

        ready = ready && !Goto(first, Trigger::OnTick, act).IsNull();
    }

    // Act에 들어간 실행이다.
    bool Arrive(ScriptRun& run) noexcept {
        if (run.Start() != StateTreeRunStatus::Running) {
            return false;
        }

        run.Ticks(1);
        return run.exec.ActiveIs("Root.Group.Act");
    }

    ObjectHandle first;
    ObjectHandle act;
    ObjectHandle after;
    StateTreeScriptTaskNode* task = nullptr;
};

struct LinkCase {
    LinkType type;
    // 요청한 Tick 뒤의 활성 경로다. 끝났으면 비었다.
    StringView path;
};

constexpr LinkCase LinkCases[] = {{LinkType::None, "Root.Group.Act"},
                                  {LinkType::GotoState, "Root.After"},
                                  {LinkType::Parent, "Root.Group.First"},
                                  {LinkType::NextState, "Root.Group.Act"},
                                  {LinkType::NextSelectableState, "Root.Group.Open"},
                                  {LinkType::NextParent, "Root.After"},
                                  {LinkType::NextSelectableParent, "Root.After"},
                                  {LinkType::Succeeded, ""},
                                  {LinkType::Failed, ""}};

// task의 outputs 첫 멤버를 전역 매개변수 parameters의 Value로 내보내는 출력 binding이다.
bool ExportTotal(ExecScene& exec, const Guid& parameters, const Guid& task) noexcept {
    const StateTreeBindingSegment to[] = {state_tree_parameter_test::BagValue()};
    const StateTreeBindingSegment from[] = {
        FieldSegment<NodeData>(exec, "outputs"),
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(0))};
    return state_tree_binding_test::Bind(exec.scene, exec.tree, parameters,
                                         Span<const StateTreeBindingSegment>(to), task,
                                         Span<const StateTreeBindingSegment>(from));
}

// condition의 left가 ReportedTotal일 때만 전환하게 한다. left는 task의 outputs 첫 멤버이거나,
// parameters가 비지 않았으면 그 전역 매개변수의 Value다.
bool RequireTotal(ActorTree& tree, ObjectHandle transition, const Guid& task,
                  const Guid& parameters = {}) noexcept {
    const ObjectHandle node = tree.scene.Node<StateTreeCompareIntCondition>(tree.tree, "Total");
    auto* const condition = tree.Get<StateTreeCompareIntCondition>(node);
    if (condition == nullptr || !tree.scene.AddCondition(transition, node)) {
        return false;
    }

    condition->instance.right = ReportedTotal;
    const StateTreeBindingSegment left[] = {
        FieldSegment<StateTreeCompareIntConditionInstanceData>(tree, "left")};
    if (parameters != Guid{}) {
        const StateTreeBindingSegment value[] = {state_tree_parameter_test::BagValue()};
        return state_tree_binding_test::Bind(
            tree.scene, tree.tree, parameters, Span<const StateTreeBindingSegment>(value),
            condition->id, Span<const StateTreeBindingSegment>(left));
    }

    return FeedFromOutput<NodeData>(tree, task, 0, condition->id,
                                    Span<const StateTreeBindingSegment>(left));
}

// source의 첫 dispatcher의 경로다.
void DispatcherPath(ExecScene& exec, StateTreeBindingSegment (&out)[2]) noexcept {
    out[0] = FieldSegment<NodeData>(exec, "dispatchers", 0);
    out[1] = FieldSegment<StateTreeScriptDispatcher>(exec, "dispatcher");
}

// 등록하지 않은 노드의 객체다. 도는 노드가 없다.
template <class T, class Call>
void CallLoose(ScriptScene& scene, StringView className, Call&& call) noexcept {
    auto loose = scene.world->CreateScriptObject(Program.ClassId(className), scene.owner,
                                                 ScriptObjectPrepare{});
    REQUIRE(loose);
    CHECK(scene.world->With<T>(loose.Value().Handle(), call));
    scene.world->DestroyScriptObject(loose.Value().Handle());
}

} // namespace

// 스크립트가 보낸 event로 옮겨 간다. 빈 태그는 tree가 거부한다. origin은 이름으로 남는다.
TEST(StateTreeScriptCalls_SendEvent) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptTaskTree tree(Program, "Sender");
    REQUIRE(tree.ready);
    const ObjectHandle heard = tree.Child(tree.root, "Heard");
    auto* const transition =
        tree.Get<StateTreeTransition>(tree.Goto(tree.act, Trigger::OnEvent, heard));
    REQUIRE(transition != nullptr && !tree.Task(heard, "H").IsNull());
    transition->requiredEvent.tag.id = scene.tags.Id("Game.Mode");
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(run.exec.ActiveIs("Root.Act"));
    const StringView expected[] = {"an event with an invalid tag and payload has been sent"};
    CHECK(LoggedExactly(logs, expected));

    tags::Tag other;
    other.id = scene.tags.Id("Other");
    CHECK(scene.world->With<StateTreeScriptTask>(
        run.ObjectOf(tree.task->id),
        [&](StateTreeScriptTask& object) noexcept { object.SendEventWithOrigin(other, "Door"); }));
    const auto door = scene.names.TryIntern("Door");
    REQUIRE(door);
    const StateTreeEventQueue& queue = run.exec.data.Events();
    uint64 sequence = 0;
    const StateTreeSharedEvent* last = nullptr;
    while (const StateTreeSharedEvent* const event = queue.Next(sequence, queue.LastSequence())) {
        last = event;
    }

    REQUIRE(last != nullptr);
    CHECK((*last)->tag.id == other.id && (*last)->origin == door.Value());
    CHECK(queue.Size() == 2);
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Heard"));
    CHECK(LoggedExactly(logs, expected));
}

// 이름표의 대상 종류마다 전환과 같은 상태로 간다.
TEST(StateTreeScriptCalls_RequestTransition) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    for (const LinkCase& entry : LinkCases) {
        LinkTree tree("Asker");
        REQUIRE(tree.ready);
        const ObjectHandle target = entry.type == LinkType::GotoState ? tree.after : ObjectHandle{};
        REQUIRE(AddLink(tree, tree.task->stateLinks, "Other", LinkType::None));
        REQUIRE(AddLink(tree, tree.task->stateLinks, "Go", entry.type, target));
        ScriptRun run(tree.Build(), scene);
        REQUIRE(tree.Arrive(run));
        run.Ticks(1);
        CHECK(run.exec.ActiveIs(entry.path));
        const StateTreeRunStatus status = run.exec.context.RunStatus();
        CHECK((status == StateTreeRunStatus::Running) == !entry.path.IsEmpty());
        CHECK(entry.type != LinkType::Succeeded || status == StateTreeRunStatus::Succeeded);
        CHECK(entry.type != LinkType::Failed || status == StateTreeRunStatus::Failed);
    }

    // 급한 요청이 순서와 상관없이 이긴다.
    LinkTree hasty("Hasty");
    REQUIRE(hasty.ready);
    REQUIRE(AddLink(hasty, hasty.task->stateLinks, "Go", LinkType::GotoState, hasty.first));
    REQUIRE(AddLink(hasty, hasty.task->stateLinks, "Now", LinkType::GotoState, hasty.after));
    ScriptRun run(hasty.Build(), scene);
    REQUIRE(hasty.Arrive(run));
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.After"));
    CHECK(logs.Warnings() == 0);

    // 없는 이름은 알리고 무시한다.
    LinkTree missing("Asker");
    REQUIRE(missing.ready);
    REQUIRE(AddLink(missing, missing.task->stateLinks, "go", LinkType::GotoState, missing.after));
    ScriptRun lost(missing.Build(), scene);
    REQUIRE(missing.Arrive(lost));
    lost.Ticks(1);
    CHECK(lost.exec.ActiveIs("Root.Group.Act"));
    const StringView expected[] = {"script node Asker has no state link named Go"};
    CHECK(LoggedExactly(logs, expected));
}

// evaluator도 요청하지만 자기 상태가 없어 상태를 기준으로 하는 대상은 컴파일하지 않는다.
// condition 안의 요청은 거부된다.
TEST(StateTreeScriptCalls_RequestOutsideStates) {
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    for (const LinkType type :
         {LinkType::GotoState, LinkType::Parent, LinkType::NextState, LinkType::NextSelectableState,
          LinkType::NextParent, LinkType::NextSelectableParent}) {
        Logs logs;
        LinkTree tree("Asker");
        const ObjectHandle node = tree.scene.Node<StateTreeScriptEvaluatorNode>(tree.tree, "Guide");
        auto* const guide = tree.Get<StateTreeScriptEvaluatorNode>(node);
        REQUIRE(tree.ready && guide != nullptr);
        REQUIRE(tree.scene.Add(tree.tree, &StateTree::evaluators, node));
        guide->scriptClass = ClassRef<StateTreeScriptEvaluator>(Program.ClassId("Guide"));
        const bool absolute = type == LinkType::GotoState;
        REQUIRE(
            AddLink(tree, guide->stateLinks, "Go", type, absolute ? tree.after : ObjectHandle{}));
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        CHECK((templ.Get() != nullptr) == absolute);
        if (!absolute) {
            CHECK(logs.Contains("Failed to resolve transition, there's no selectable"));
            continue;
        }

        REQUIRE(templ.Get() != nullptr);
        ScriptRun run(templ, scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.After"));
        // Start는 상태에 들어가기 전에 evaluator를 한 번 돌린다. 그때의 요청은 버린다.
        const StringView expected[] = {"can't request a transition without an active frame"};
        CHECK(LoggedExactly(logs, expected));
    }

    // 없는 상태를 가리키면 컴파일하지 않는다.
    {
        Logs logs;
        LinkTree tree("Asker");
        REQUIRE(tree.ready && AddLink(tree, tree.task->stateLinks, "Go", LinkType::GotoState));
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Contains("Failed to resolve transition to state"));
    }

    Logs logs;
    LinkTree tree("Hearer");
    const ObjectHandle node = tree.scene.Node<StateTreeScriptConditionNode>(tree.tree, "Wonder");
    auto* const wondering = tree.Get<StateTreeScriptConditionNode>(node);
    REQUIRE(tree.ready && wondering != nullptr);
    REQUIRE(tree.scene.AddCondition(tree.Goto(tree.act, Trigger::OnTick, tree.first), node));
    wondering->scriptClass = ClassRef<StateTreeScriptCondition>(Program.ClassId("Wondering"));
    REQUIRE(AddLink(tree, wondering->stateLinks, "Go", LinkType::GotoState, tree.after));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(tree.Arrive(run));
    // 거부한 요청이 다음 Tick에 처리되지도 않는다.
    run.Ticks(2);
    CHECK(run.exec.ActiveIs("Root.Group.Act"));
    const StringView refused =
        "script node Wonder can't request a transition while it is evaluated";
    const StringView expected[] = {refused, refused};
    CHECK(LoggedExactly(logs, expected));
}

// 고르는 중인 상태의 condition과 consideration에서도 주인을 알고 event를 보낸다.
TEST(StateTreeScriptCalls_DuringSelection) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    {
        ActorTree tree(TypeId{});
        REQUIRE(tree.ready);
        const ObjectHandle first = tree.Child(tree.root, "First");
        const ObjectHandle other = tree.Child(tree.root, "Other");
        const ObjectHandle node = tree.scene.Node<StateTreeScriptConditionNode>(tree.tree, "Scout");
        auto* const scout = tree.Get<StateTreeScriptConditionNode>(node);
        REQUIRE(scout != nullptr && tree.scene.AddEnterCondition(first, node));
        REQUIRE(!tree.Task(first, "F").IsNull() && !tree.Task(other, "O").IsNull());
        scout->scriptClass = ClassRef<StateTreeScriptCondition>(Program.ClassId("Scout"));
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        CHECK(run.exec.ActiveIs("Root.First"));
        CHECK(run.exec.data.Events().Size() == 1);
    }

    ActorTree tree(TypeId{});
    REQUIRE(tree.ready);
    const ObjectHandle low = tree.Child(tree.root, "Low");
    const ObjectHandle high = tree.Child(tree.root, "High");
    const ObjectHandle node = tree.scene.Node<StateTreeScriptConsiderationNode>(tree.tree, "Judge");
    auto* const judge = tree.Get<StateTreeScriptConsiderationNode>(node);
    REQUIRE(judge != nullptr && tree.scene.Add(high, &StateTreeState::considerations, node));
    REQUIRE(!tree.Task(low, "L").IsNull() && !tree.Task(high, "H").IsNull());
    REQUIRE(!tree.Consideration(low, "Half", 0.5f).IsNull());
    tree.Get<StateTreeState>(tree.root)->selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility;
    judge->scriptClass = ClassRef<StateTreeScriptConsideration>(Program.ClassId("Judge"));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    CHECK(run.exec.ActiveIs("Root.High"));
    CHECK(run.exec.data.Events().Size() == 1);
    CHECK(logs.Warnings() == 0);
}

// 뿌리의 스크립트가 알린 것을 Act의 스크립트가 듣고 끝낸다. 나간 뒤에는 듣지 않는다. 듣는 쪽이 없는
// dispatcher는 알리지 않고, 없는 이름은 알린다.
TEST(StateTreeScriptCalls_Delegates) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    const auto nothing = [](auto&) noexcept {};
    {
        ScriptTaskTree tree(Program, "Hearer");
        REQUIRE(tree.ready);
        StateTreeScriptTaskNode* const talker = AddScriptTask(tree, tree.root, Program, "Talker");
        REQUIRE(talker != nullptr);
        REQUIRE(AddEntry(tree, talker->instance.dispatchers, "Ping", nothing));
        REQUIRE(AddEntry(tree, talker->instance.dispatchers, "Silent", nothing));
        REQUIRE(AddEntry(tree, tree.task->instance.listeners, "FromTalker", nothing));
        StateTreeBindingSegment from[2];
        DispatcherPath(tree, from);
        const StateTreeBindingSegment to[] = {
            FieldSegment<NodeData>(tree, "listeners", 0),
            FieldSegment<StateTreeScriptListener>(tree, "listener")};
        REQUIRE(state_tree_binding_test::Bind(
            tree.scene, tree.tree, talker->id, Span<const StateTreeBindingSegment>(from),
            tree.task->id, Span<const StateTreeBindingSegment>(to)));
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        CHECK(logs.Warnings() == 0);
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.Done"));
        run.Ticks(SettleTicks);
        const StringView expected[] = {"heard the talker"};
        CHECK(LoggedExactly(logs, expected));
    }

    // 전환이 듣는다.
    Logs transitionLogs;
    ScriptTaskTree tree(Program, "Talker");
    REQUIRE(tree.ready);
    const ObjectHandle heard = tree.Child(tree.root, "Heard");
    const ObjectHandle transition = tree.Goto(tree.act, Trigger::OnDelegate, heard);
    REQUIRE(!tree.Task(heard, "H").IsNull() && !transition.IsNull());
    REQUIRE(AddEntry(tree, tree.task->instance.dispatchers, "Ping", nothing));
    StateTreeBindingSegment from[2];
    DispatcherPath(tree, from);
    const StateTreeBindingSegment to[] = {
        state_tree_binding_test::Segment(state_tree_delegate_test::TransitionListenerField())};
    REQUIRE(state_tree_binding_test::Bind(
        tree.scene, tree.tree, tree.task->id, Span<const StateTreeBindingSegment>(from),
        tree.Get<StateTreeTransition>(transition)->id, Span<const StateTreeBindingSegment>(to)));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Heard"));
    const StringView expected[] = {"script node Subject has no dispatcher named Silent"};
    CHECK(LoggedExactly(transitionLogs, expected));
}

// Tick을 끈 task가 기다린 뒤 바꾼 출력을, 그 자리에서 보낸 event나 끝남의 전환 condition이 본다.
// 출력 binding으로 내보낸 자리에서도 같다.
TEST(StateTreeScriptCalls_OutputsBeforeCalls) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    struct Case {
        StringView script;
        Trigger trigger;
        bool exported;
    };
    for (const Case& entry : {Case{"Reporter", Trigger::OnEvent, false},
                              Case{"Closer", Trigger::OnStateSucceeded, false},
                              Case{"Reporter", Trigger::OnEvent, true},
                              Case{"Closer", Trigger::OnStateSucceeded, true}}) {
        ActorTree tree(TypeId{});
        REQUIRE(tree.ready);
        const ObjectHandle act = tree.Child(tree.root, "Act");
        const ObjectHandle done = tree.Child(tree.root, "Done");
        StateTreeScriptTaskNode* const task = AddScriptTask(tree, act, Program, entry.script);
        const ObjectHandle transition = tree.Goto(act, entry.trigger, done);
        REQUIRE(task != nullptr && !transition.IsNull() && !tree.Task(done, "D").IsNull());
        if (entry.trigger == Trigger::OnEvent) {
            tree.Get<StateTreeTransition>(transition)->requiredEvent.tag.id =
                scene.tags.Id("Other");
        }

        const IntMember outputs[] = {{"Total", -1}};
        task->shouldCallTick = false;
        REQUIRE(MakeIntBag(tree, outputs, task->instance.outputs));
        const Guid globals =
            entry.exported ? state_tree_parameter_test::AddGlobals(tree, -1) : Guid{};
        REQUIRE(!entry.exported || ExportTotal(tree, globals, task->id));
        REQUIRE(RequireTotal(tree, transition, task->id, globals));
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.Act"));
        scene.Frames(2);
        run.Ticks(1);
        CHECK(run.exec.ActiveIs("Root.Done"));
    }

    CHECK(logs.Warnings() == 0);
}

// delegate를 듣고 바꾼 출력도 곧바로 나간다.
TEST(StateTreeScriptCalls_OutputsAfterDelegate) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    ScriptTaskTree tree(Program, "Counted");
    REQUIRE(tree.ready);
    const auto nothing = [](auto&) noexcept {};
    StateTreeScriptTaskNode* const talker = AddScriptTask(tree, tree.root, Program, "Talker");
    const ObjectHandle done = tree.Child(tree.root, "Done");
    const ObjectHandle transition = tree.Goto(tree.act, Trigger::OnTick, done);
    REQUIRE(talker != nullptr && !tree.Task(done, "D").IsNull() && !transition.IsNull());
    REQUIRE(AddEntry(tree, talker->instance.dispatchers, "Ping", nothing));
    REQUIRE(AddEntry(tree, talker->instance.dispatchers, "Silent", nothing));
    REQUIRE(AddEntry(tree, tree.task->instance.listeners, "FromTalker", nothing));
    StateTreeBindingSegment from[2];
    DispatcherPath(tree, from);
    const StateTreeBindingSegment to[] = {FieldSegment<NodeData>(tree, "listeners", 0),
                                          FieldSegment<StateTreeScriptListener>(tree, "listener")};
    REQUIRE(state_tree_binding_test::Bind(tree.scene, tree.tree, talker->id,
                                          Span<const StateTreeBindingSegment>(from), tree.task->id,
                                          Span<const StateTreeBindingSegment>(to)));
    const IntMember outputs[] = {{"Total", -1}};
    // 뒤의 Tick이 대신 내보내지 않게 한다.
    tree.task->shouldCallTick = false;
    const Guid globals = state_tree_parameter_test::AddGlobals(tree, -1);
    REQUIRE(MakeIntBag(tree, outputs, tree.task->instance.outputs));
    REQUIRE(ExportTotal(tree, globals, tree.task->id));
    REQUIRE(RequireTotal(tree, transition, tree.task->id, globals));
    ScriptRun run(tree.Build(), scene);
    REQUIRE(run.Start() == StateTreeRunStatus::Running);
    run.Ticks(1);
    CHECK(run.exec.ActiveIs("Root.Done"));
    CHECK(logs.Warnings() == 0);
}

// 주인은 tree가 움직이는 Actor다. AI Controller에 붙은 tree면 그 Pawn이다.
TEST(StateTreeScriptCalls_Owner) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    auto pawn = scene.world->SpawnActor<Pawn>();
    auto controller = scene.world->SpawnActor<AiController>();
    REQUIRE(pawn && controller);
    REQUIRE(scene.world->With<Controller>(controller.Value(), [&](Controller& value) noexcept {
        return value.Possess(pawn.Value());
    }));
    struct Case {
        ObjectHandle owner;
        ObjectHandle actor;
        ObjectHandle controller;
    };
    const Case cases[] = {{scene.owner, scene.owner, {}},
                          {pawn.Value(), pawn.Value(), controller.Value()},
                          {controller.Value(), pawn.Value(), controller.Value()}};
    for (const Case& entry : cases) {
        ScriptTaskTree tree(Program, "Looker");
        REQUIRE(tree.ready);
        scene.owner = entry.owner;
        ScriptRun run(tree.Build(), scene);
        REQUIRE(run.Start() == StateTreeRunStatus::Running);
        const ObjectHandle object = run.ObjectOf(tree.task->id);
        CHECK(scene.IntIs(object, "Looker.Found",
                          entry.controller.IsNull() ? FoundActor : FoundBoth));
        CHECK(scene.world->With<StateTreeScriptTask>(
            object, [&](StateTreeScriptTask& value) noexcept {
                CHECK(value.OwnerActor().Handle() == entry.actor);
                CHECK(value.OwnerController().Handle() == entry.controller);
            }));
    }

    CHECK(logs.Warnings() == 0);
}

// 노드가 돌지 않으면 부르는 것마다 알리고 무시한다. 주인은 비었다.
TEST(StateTreeScriptCalls_NotRunning) {
    Logs logs;
    ScriptScene scene(Program);
    REQUIRE(scene.ready);
    CallLoose<StateTreeScriptTask>(scene, "Looker", [&](StateTreeScriptTask& task) noexcept {
        tags::Tag tag;
        tag.id = scene.tags.Id("Other");
        task.SendEvent(tag);
        task.SendEventWithOrigin(tag, "Door");
        task.RequestTransition("Go", StateTreeTransitionPriority::High);
        task.BroadcastDelegate("Ping");
        CHECK(!task.ReadReference("Health") && !task.WriteReference("Health"));
        CHECK(!task.IsReferenceValid("Health"));
        CHECK(task.OwnerActor().Handle().IsNull());
        CHECK(task.OwnerController().Handle().IsNull());
    });
    const StringView expected[] = {
        "State Tree script node (none) called SendEvent while it is not running",
        "called SendEventWithOrigin while",
        "called RequestTransition while",
        "called BroadcastDelegate while",
        "called ReadReference while",
        "called WriteReference while",
        "called IsReferenceValid while"};
    CHECK(LoggedExactly(logs, expected));
}

} // namespace state_tree_script_call_tests_file

} // namespace rocks::test
