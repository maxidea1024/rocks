#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>

// 상태의 필요 event 실행 시험이다(Docs/Design/StateTree 9.4·9.7·9.9절, SR3a): 요청의 event와
// 대기열, event마다 다시 고르기, 선행 조건을 보지 않는 조상, 유지·다시 들어가기,
// TryFollowTransitions, event를 읽는 매개변수와 property ref.
namespace rocks::test {

namespace state_tree_events_selection_tests_file {

namespace {

using namespace state_tree_event_test;
using Behavior = StateTreeStateSelectionBehavior;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

constexpr uint32 EnterExit = state_tree_exec_test::Calls(TestCall::EnterState, TestCall::ExitState);
constexpr int32 DefaultValue = 77;
constexpr int32 StateValue = 2;

// Root(task RT){A, ...}다. A에서 시작한다. 시험이 나머지 상태를 더한다.
struct SelectionTree : EventScene {
    SelectionTree() noexcept {
        root = Root("Root");
        a = Child(root, "A");
        ready = Ready() && !Task(root, "RT").IsNull() && !a.IsNull();
    }

    // payload가 TestContextValue인 event 서술이다.
    static StateTreeEventDesc Valued(const Guid& tag, bool consume = true) noexcept {
        return EventDesc(tag, GeneratedType<TestContextValue>::Id(), consume);
    }

    // parent 아래에 태그 tag의 필요 event가 있는 상태를 만들고, 그 event의 value를 받는 task를
    // 둔다.
    ObjectHandle Waiting(ObjectHandle parent, StringView name, const Guid& tag, StringView taskName,
                         bool consume = true) noexcept {
        const ObjectHandle state = Child(parent, name);
        if (!RequireEvent(*this, state, Valued(tag, consume)) || !Fed(state, state, taskName)) {
            return {};
        }

        return state;
    }

    // owner의 event value를 받는 task를 state에 더한다. event가 없으면 DefaultValue로 남는다.
    bool Fed(ObjectHandle state, ObjectHandle owner, StringView taskName) noexcept {
        const ObjectHandle task = Task(state, taskName);
        if (!FeedProbe<ProbeTask>(*this, StateId(*this, owner), task)) {
            return false;
        }

        Get<ProbeTask>(task)->instance.value = DefaultValue;
        return true;
    }

    // state에 enter condition을 더한다. owner의 event value가 expected일 때만 통과한다.
    bool EnterWhen(ObjectHandle state, ObjectHandle owner, StringView name,
                   int32 expected) noexcept {
        const ObjectHandle condition = EnterCondition(state, name, true);
        if (!FeedProbe<ProbeCondition>(*this, StateId(*this, owner), condition)) {
            return false;
        }

        Get<ProbeCondition>(condition)->compareValue = true;
        Get<ProbeCondition>(condition)->expectedValue = expected;
        return true;
    }

    // value들을 태그 mode로 보내고 Tick한 활성 경로가 path인지다.
    template <class... Values>
    bool Ticks(StringView path, Values... values) noexcept {
        return TicksTo(*this, path, [&](StateTreeExecutionContext& context) noexcept {
            static_cast<void>(context);
            return (Send(*this, context, mode, values) && ... && true);
        });
    }

    ObjectHandle root;
    ObjectHandle a;
    bool ready = false;
};

} // namespace

// 요청한 대상 상태는 전환이 고른 event를 쓰고, 그 자식은 대기열에서 고른다.
TEST(StateTreeEvents_SelectionTargetEvent) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT", false);
    const ObjectHandle k = tree.Waiting(p, "K", tree.mode, "KT", false);
    REQUIRE(!p.IsNull() && !k.IsNull());
    const ObjectHandle transition =
        OnEvent(tree, tree.a, p, SelectionTree::Valued(tree.mode, false));
    REQUIRE(RequireValue(tree, transition, "X", 2));
    CHECK(tree.Ticks("Root.P.K", 1, 2));
    CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 1, 2));
    CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 2));
    CHECK(ValuesAre(tree.log, "KT", TestCall::EnterState, 1));
}

// 요청에 event가 없거나 서술에 맞지 않으면 대기열의 첫 맞는 event를 쓴다. 없으면 고를 수 없다.
TEST(StateTreeEvents_SelectionQueue) {
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle b = tree.Waiting(tree.root, "B", tree.mode, "BT");
        REQUIRE(!b.IsNull());
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, b).IsNull());
        CHECK(tree.Ticks("Root.A"));
        CHECK(TicksTo(tree, "Root.A", [&](StateTreeExecutionContext& context) noexcept {
            return Send(tree, context, tree.other, 9);
        }));
        CHECK(TicksTo(tree, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
            return Send(tree, context, tree.other, 9) && Send(tree, context, tree.fight, 5) &&
                   Send(tree, context, tree.mode, 6);
        }));
        CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 5));
    }

    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle b = tree.Waiting(tree.root, "B", tree.mode, "BT");
    REQUIRE(!b.IsNull());
    REQUIRE(!OnEvent(tree, tree.a, b, SelectionTree::Valued(Guid{})).IsNull());
    CHECK(TicksTo(tree, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
        return Send(tree, context, tree.other, 1) && Send(tree, context, tree.mode, 2);
    }));
    CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 2));
}

// 형제로 대신 고를 때는 그 형제가 요청의 대상이 되어 요청의 event를 쓴다.
TEST(StateTreeEvents_SelectionFallbackSibling) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle b = tree.Waiting(tree.root, "B", tree.other, "BT");
    const ObjectHandle c = tree.Waiting(tree.root, "C", tree.mode, "CT");
    REQUIRE(!b.IsNull() && !c.IsNull());
    const ObjectHandle transition = tree.Link(tree.a, Trigger::OnEvent, Type::NextSelectableState);
    REQUIRE(!transition.IsNull());
    tree.Get<StateTreeTransition>(transition)->requiredEvent = SelectionTree::Valued(Guid{});
    REQUIRE(RequireValue(tree, transition, "X", 3));
    CHECK(tree.Ticks("Root.C", 2, 3));
    CHECK(ValuesAre(tree.log, "CT", TestCall::EnterState, 3));
}

// event마다 enter condition과 자식 고르기를 다시 해서 처음 되는 event를 쓴다. 실패한 시도는
// 소비하지 않는다.
TEST(StateTreeEvents_SelectionTriesEvents) {
    // 자기 enter condition이다.
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle b = tree.Waiting(tree.root, "B", tree.mode, "BT");
        REQUIRE(!b.IsNull() && tree.EnterWhen(b, b, "BC", 3));
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, b).IsNull());
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.B", 1, 3, 4));
        CHECK(ValuesAre(tree.log, "BC", TestCall::TestCondition, 1, 3));
        CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 3));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 4));
        CHECK(tree.Ticks("Root.A", 1, 4));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 4));
    }

    // 자식이 부모의 event를 보고 거부한다.
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
        const ObjectHandle k = tree.Child(p, "K");
        REQUIRE(!p.IsNull() && tree.EnterWhen(k, p, "KC", 2));
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, p).IsNull());
        CHECK(tree.Ticks("Root.P.K", 1, 2, 3));
        CHECK(ValuesAre(tree.log, "KC", TestCall::TestCondition, 1, 2));
        CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 2));
    }

    // 거부한 자식 K1의 event는 뒤 자식 K2를 고른 결과에 남지 않는다.
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle p = tree.Child(tree.root, "P");
        const ObjectHandle first = tree.Waiting(p, "K1", tree.mode, "K1T");
        REQUIRE(!first.IsNull() && !tree.Child(p, "K2").IsNull());
        REQUIRE(!tree.EnterCondition(first, "No", false).IsNull());
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, p).IsNull());
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.P.K2", 1, 2));
        CHECK(tree.log.Count("No", TestCall::TestCondition) == 2);
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 2));
    }
}

// 선행 조건을 보지 않는 조상은 맞는 event가 있으면 쓰고 없으면 event 없이 이어 간다.
TEST(StateTreeEvents_SelectionAncestor) {
    for (const bool check : {true, false}) {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
        const ObjectHandle k = tree.Child(p, "K");
        REQUIRE(!k.IsNull());
        tree.Get<StateTreeState>(p)->checkPrerequisitesWhenActivatingChildDirectly = check;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, k).IsNull());
        CHECK(tree.Ticks("Root.P.K", 4));
        CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 4));
        CHECK(tree.Ticks(check ? "Root.A" : "Root.P.K"));
        CHECK(check ? ValuesAre(tree.log, "PT", TestCall::EnterState)
                    : ValuesAre(tree.log, "PT", TestCall::EnterState, DefaultValue));
    }
}

// 소스 공통 조상으로 남는 상태는 옛 event를 두고, 대상이라 유지되는 상태는 새로 고른 event를
// 받는다. 새 event가 없으면 대상을 고를 수 없다.
TEST(StateTreeEvents_SelectionRetained) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    const ObjectHandle k = tree.Child(p, "K");
    const ObjectHandle k2 = tree.Child(p, "K2");
    REQUIRE(tree.Fed(k, p, "KT") && tree.Fed(k2, p, "K2T"));
    REQUIRE(!OnEvent(tree, tree.a, p, EventDesc(tree.mode)).IsNull());
    REQUIRE(!OnEvent(tree, k, k2, EventDesc(tree.other)).IsNull());
    // 전환의 서술은 태그 없이 형식만 본다(대상 P의 태그와 맞출 수 있다).
    const ObjectHandle back = OnEvent(tree, k2, p, SelectionTree::Valued(Guid{}));
    REQUIRE(RequireValue(tree, back, "Back", 9));
    ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    REQUIRE(run.ActiveIs("Root.P.K"));
    CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 1));
    CHECK(ValuesAre(tree.log, "KT", TestCall::EnterState, 1));

    // P는 대상 앞에서 유지된다: 새 event 5가 있어도 1을 둔다.
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 5) && Send(tree, run.context, tree.other, 9));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    REQUIRE(run.ActiveIs("Root.P.K2"));
    CHECK(CallsAre(tree.log, "KT.Exit+ K2T.Enter+", EnterExit));
    CHECK(ValuesAre(tree.log, "K2T", TestCall::EnterState, 1));

    // P로 가는 전환인데 P가 받을 event가 없다.
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.other, 9));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.P.K2"));
    CHECK(CallsAre(tree.log, "", EnterExit));

    // P가 대상이다: 나갈 때는 옛 event 1, 들어갈 때는 새 event 5를 읽는다.
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 5) && Send(tree, run.context, tree.other, 9));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.P.K"));
    CHECK(CallsAre(tree.log, "K2T.Exit+ PT.Exit= PT.Enter= KT.Enter+", EnterExit));
    CHECK(ValuesAre(tree.log, "PT", TestCall::ExitState, 1));
    CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 5));
    CHECK(ValuesAre(tree.log, "KT", TestCall::EnterState, 5));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 같은 상태로 새로 들어가면 나가는 instance는 옛 event를, 들어가는 instance는 새 event를 읽는다.
TEST(StateTreeEvents_SelectionReenter) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    REQUIRE(!p.IsNull());
    REQUIRE(!OnEvent(tree, tree.a, p, EventDesc(tree.mode)).IsNull());
    const ObjectHandle again = OnEvent(tree, p, p, EventDesc(tree.mode));
    REQUIRE(!again.IsNull());
    tree.Get<StateTreeTransition>(again)->reactivateTargetState =
        StateTreeTransitionChangeTypeRules::ForceChanged;
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        ExecRun run(tree.Build(), allocator, &tree.names.dictionary);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        REQUIRE(run.context.Tick(0.1f) == Status::Running);
        REQUIRE(run.ActiveIs("Root.P"));
        tree.log.Clear();
        REQUIRE(Send(tree, run.context, tree.mode, 2));
        REQUIRE(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(tree.log, "PT.Exit+ PT.Enter+", EnterExit));
        CHECK(ValuesAre(tree.log, "PT", TestCall::ExitState, 1));
        CHECK(ValuesAre(tree.log, "PT", TestCall::EnterState, 2));
        CHECK(run.context.Stop() == Status::Stopped);
        CHECK(ValuesAre(tree.log, "PT", TestCall::ExitState, 1, 2));
    }

    // 상태가 가진 event까지 모두 놓았다.
    CHECK(allocator.live == 0);
}

// TryFollowTransitions의 OnEvent 전환이다. 바깥 요청의 event가 있으면 서술을 보지 않고 그것 하나만
// 쓰고, 없으면 대기열의 맞는 event를 차례로 쓴다. 성공하면 바로 소비한다.
TEST(StateTreeEvents_SelectionFollowTransitions) {
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle f = tree.Child(tree.root, "F");
        const ObjectHandle b = tree.Child(tree.root, "B");
        REQUIRE(!b.IsNull());
        tree.Get<StateTreeState>(f)->selectionBehavior = Behavior::TryFollowTransitions;
        REQUIRE(!OnEvent(tree, tree.a, f, EventDesc(tree.mode)).IsNull());
        const ObjectHandle follow = OnEvent(tree, f, b, SelectionTree::Valued(tree.other));
        REQUIRE(RequireValue(tree, follow, "X", 4));
        CHECK(TicksTo(tree, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
            return Send(tree, context, tree.other, 1) && Send(tree, context, tree.mode, 4);
        }));
        CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 4));
    }

    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle f = tree.Child(tree.root, "F");
    const ObjectHandle b = tree.Waiting(tree.root, "B", tree.other, "BT", false);
    REQUIRE(!b.IsNull());
    tree.Get<StateTreeState>(f)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, f).IsNull());
    const ObjectHandle follow = OnEvent(tree, f, b, SelectionTree::Valued(tree.other));
    REQUIRE(RequireValue(tree, follow, "X", 2));
    REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.other));
    CHECK(TicksTo(tree, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
        return Send(tree, context, tree.other, 1) && Send(tree, context, tree.other, 2) &&
               Send(tree, context, tree.other, 3);
    }));
    CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 1, 2));
    CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 2));
    CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 3));
}

// 따라가며 선택에서 빠진 상태의 event도 그 상태의 서술에 따라 소비한다(UE는 SelectionEvents에
// 남긴다). 따라가지 못한 시도의 것은 소비하지 않는다.
TEST(StateTreeEvents_SelectionFollowDropped) {
    // F가 받은 event다.
    for (const bool consume : {true, false}) {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle f = tree.Waiting(tree.root, "F", tree.mode, "FT", consume);
        const ObjectHandle g = tree.Child(tree.root, "G");
        REQUIRE(!f.IsNull() && !g.IsNull());
        tree.Get<StateTreeState>(f)->selectionBehavior = Behavior::TryFollowTransitions;
        REQUIRE(!OnEvent(tree, tree.a, f, EventDesc(tree.mode, Guid{}, false)).IsNull());
        REQUIRE(!tree.Goto(f, Trigger::OnTick, g).IsNull());
        REQUIRE(RecordRemaining(tree, tree.root, "Left", tree.mode));
        CHECK(tree.Ticks("Root.G", 1, 2));
        CHECK(consume ? ValuesAre(tree.log, "Left", TestCall::TestCondition, 2)
                      : ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 2));
        CHECK(tree.log.Count("FT", TestCall::EnterState) == 0);
    }

    // 더 높은 우선순위로 덮인 G1의 event다.
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle f = tree.Child(tree.root, "F");
        const ObjectHandle first = tree.Waiting(tree.root, "G1", tree.mode, "G1T");
        const ObjectHandle second = tree.Child(tree.root, "G2");
        REQUIRE(!first.IsNull() && !second.IsNull());
        tree.Get<StateTreeState>(f)->selectionBehavior = Behavior::TryFollowTransitions;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, f).IsNull());
        REQUIRE(!tree.Goto(f, Trigger::OnTick, first).IsNull());
        REQUIRE(!tree.Goto(f, Trigger::OnTick, second, StateTreeTransitionPriority::High).IsNull());
        REQUIRE(RecordRemaining(tree, tree.root, "Left", tree.mode));
        CHECK(tree.Ticks("Root.G2", 1, 2));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 2));
    }

    // F의 첫 event 1로는 따라가지 못하고 2로 따라간다.
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle f = tree.Waiting(tree.root, "F", tree.mode, "FT");
    const ObjectHandle g = tree.Child(tree.root, "G");
    REQUIRE(!f.IsNull() && !g.IsNull());
    tree.Get<StateTreeState>(f)->selectionBehavior = Behavior::TryFollowTransitions;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, f).IsNull());
    const ObjectHandle follow = tree.Goto(f, Trigger::OnTick, g);
    const ObjectHandle condition = tree.TransitionCondition(follow, "X", true);
    REQUIRE(FeedProbe<ProbeCondition>(tree, StateId(tree, f), condition));
    tree.Get<ProbeCondition>(condition)->compareValue = true;
    tree.Get<ProbeCondition>(condition)->expectedValue = 2;
    REQUIRE(RecordRemaining(tree, tree.root, "Left", tree.mode));
    CHECK(tree.Ticks("Root.G", 1, 2, 3));
    CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 1, 2));
    CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 3));
}

// 대상 앞에서 유지되는 상태가 소스 밖이면 event를 새로 고르고 소비한다. 고르는 동안에는 새 event를,
// 들어간 뒤에는 쥐고 있던 옛 event를 읽는다.
TEST(StateTreeEvents_SelectionRetainedOutsideSource) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    const ObjectHandle k = tree.Child(p, "K");
    const ObjectHandle k2 = tree.Child(p, "K2");
    REQUIRE(!k.IsNull() && tree.Fed(k2, p, "K2T"));
    const ObjectHandle condition = tree.EnterCondition(k2, "K2C", true);
    REQUIRE(FeedProbe<ProbeCondition>(tree, StateId(tree, p), condition));
    REQUIRE(!OnEvent(tree, tree.a, p, EventDesc(tree.mode)).IsNull());
    REQUIRE(!OnEvent(tree, tree.root, k2, EventDesc(tree.other)).IsNull());
    REQUIRE(RecordRemaining(tree, tree.root, "Left", tree.mode));
    ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    REQUIRE(run.ActiveIs("Root.P.K"));

    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 5) && Send(tree, run.context, tree.mode, 6) &&
            Send(tree, run.context, tree.other, 9));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.P.K2"));
    CHECK(CallsAre(tree.log, "K2T.Enter+", EnterExit));
    CHECK(ValuesAre(tree.log, "K2C", TestCall::TestCondition, 5));
    CHECK(ValuesAre(tree.log, "K2T", TestCall::EnterState, 1));
    CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 6));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 새 instance로 다시 고른 상태는 옛 instance의 event를 보지 않는다. event 없이 이어 가면 그 event를
// 읽는 condition은 소스가 없어 거짓이다.
TEST(StateTreeEvents_SelectionNewInstanceIgnoresOldEvent) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    const ObjectHandle k = tree.Child(p, "K");
    const ObjectHandle k2 = tree.Child(p, "K2");
    REQUIRE(!k.IsNull() && !k2.IsNull());
    tree.Get<StateTreeState>(p)->checkPrerequisitesWhenActivatingChildDirectly = false;
    const ObjectHandle finishing = tree.Task(p, "Done");
    REQUIRE(!finishing.IsNull());
    tree.Get<ProbeTask>(finishing)->tickResult = Status::Succeeded;
    const ObjectHandle condition = tree.EnterCondition(k2, "K2C", true);
    REQUIRE(FeedProbe<ProbeCondition>(tree, StateId(tree, p), condition));
    REQUIRE(!OnEvent(tree, tree.a, p, EventDesc(tree.mode)).IsNull());
    REQUIRE(!OnEvent(tree, tree.root, k2, EventDesc(tree.other)).IsNull());
    ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    REQUIRE(run.ActiveIs("Root.P.K"));

    // P가 이 Tick에 끝나 새 instance로 고른다.
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.other, 9));
    REQUIRE(run.context.Tick(0.1f) == Status::Running);
    CHECK(!run.ActiveIs("Root.P.K2"));
    CHECK(tree.log.Count("K2C", TestCall::TestCondition) == 0);
    CHECK(run.context.Stop() == Status::Stopped);
}

// event가 없는 요청(완료 전환·문맥 요청)도 대기열에서 필요 event를 고르고 소비한다.
TEST(StateTreeEvents_SelectionRequests) {
    {
        SelectionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle b = tree.Waiting(tree.root, "B", tree.mode, "BT");
        const ObjectHandle finishing = tree.Task(tree.a, "AT");
        REQUIRE(!b.IsNull() && !finishing.IsNull());
        tree.Get<ProbeTask>(finishing)->tickResult = Status::Succeeded;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnStateSucceeded, b).IsNull());
        CHECK(tree.Ticks("Root.B", 3));
        CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 3));
    }

    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle b = tree.Waiting(tree.root, "B", tree.mode, "BT");
    REQUIRE(!b.IsNull());
    REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
    ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    const StateTreeStateHandle target = state_tree_exec_test::StateNamed(*run.data.Template(), "B");
    run.context.RequestTransition(target);
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    tree.log.Clear();
    REQUIRE(Send(tree, run.context, tree.mode, 4) && Send(tree, run.context, tree.mode, 5));
    run.context.RequestTransition(target);
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(ValuesAre(tree.log, "BT", TestCall::EnterState, 4));
    CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 5));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 자식의 매개변수는 고르는 중인 부모의 event를 읽는다. 시도하는 event가 바뀌면 다시 복사한다.
TEST(StateTreeEvents_SelectionParameters) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    const ObjectHandle k = tree.Child(p, "K");
    const ObjectHandle task = tree.Task(k, "KT");
    const ObjectHandle condition = tree.EnterCondition(k, "KC", true);
    const Guid parameters = AddParameters(tree, k, StateValue);
    REQUIRE(!p.IsNull() && !task.IsNull() && !condition.IsNull() && parameters != Guid{});
    tree.Get<ProbeCondition>(condition)->compareValue = true;
    tree.Get<ProbeCondition>(condition)->expectedValue = 6;
    REQUIRE(FeedEvent(tree, StateId(tree, p), parameters, BagValue()));
    REQUIRE(FeedNode(tree, parameters, IdOf<ProbeCondition>(tree, condition)));
    REQUIRE(FeedNode(tree, parameters, IdOf<ProbeTask>(tree, task)));
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, p).IsNull());
    CHECK(tree.Ticks("Root.P.K", 5, 6));
    CHECK(ValuesAre(tree.log, "KC", TestCall::TestCondition, 5, 6));
    CHECK(ValuesAre(tree.log, "KT", TestCall::EnterState, 6));
}

// property ref는 event를 읽을 수만 있다(SRD63). event 없이 들어간 상태에서는 자리가 없다.
TEST(StateTreeEvents_SelectionPropertyRef) {
    SelectionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle p = tree.Waiting(tree.root, "P", tree.mode, "PT");
    const ObjectHandle k = tree.Child(p, "K");
    REQUIRE(!k.IsNull());
    tree.Get<StateTreeState>(p)->checkPrerequisitesWhenActivatingChildDirectly = false;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, k).IsNull());
    bool hasEvent = true;
    uint32 calls = 0;
    CallbackOf onTask([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        ++calls;
        const PropertyRefData& refs = *context.InstanceDataAs<PropertyRefData>(node);
        int32 value = 0;
        const auto read = refs.count.TryRead(context, value);
        const auto written = refs.count.TryWrite(context, 1);
        CHECK(refs.count.GetMutablePtr<int32>(context) == nullptr);
        REQUIRE(!written);
        if (hasEvent) {
            CHECK(read && value == 8);
            CHECK(written.Error() == ErrorCode::Unsupported);
        } else {
            CHECK(!read && read.Error() == ErrorCode::NotFound);
            CHECK(written.Error() == ErrorCode::NotFound);
        }
    });
    const PropertyRefData values;
    const Guid reference = AddRefTask(tree, k, "Ref", values, &onTask);
    REQUIRE(reference != Guid{});
    REQUIRE(
        FeedEvent(tree, StateId(tree, p), reference, FieldSegment<PropertyRefData>(tree, "count")));
    CHECK(tree.Ticks("Root.P.K", 8));
    CHECK(calls == 1);
    hasEvent = false;
    CHECK(tree.Ticks("Root.P.K"));
    CHECK(calls == 2);
}

} // namespace state_tree_events_selection_tests_file

} // namespace rocks::test
