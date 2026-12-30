#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>

// OnEvent 전환 실행 시험이다(Docs/Design/StateTree 9.2·9.6·9.9절, SR3a): 태그와 payload 판정,
// event마다 condition, 소비, 우선순위와 순서, None·완료 대상, 판정 사이에 보낸 event.
namespace rocks::test {

namespace state_tree_events_transition_tests_file {

namespace {

using namespace state_tree_event_test;
using Priority = StateTreeTransitionPriority;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Type = StateTreeTransitionType;

// 사전에 없는 태그다.
constexpr Guid UnknownTag{0x5352336100000000ull, 77};
constexpr int32 EnterValue = 5;

Guid BaseType() noexcept {
    return GeneratedType<TestContextValue>::Id();
}

// Root(task RT){A, B, C}다. A에서 시작한다.
struct TransitionTree : EventScene {
    TransitionTree() noexcept {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        c = Child(root, "C");
        ready = Ready() && !Task(root, "RT").IsNull() && !c.IsNull();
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
    ObjectHandle b;
    ObjectHandle c;
    bool ready = false;
};

// 태그가 desc인 전환에 무엇을 담아 보내는지다.
enum class Sent {
    Nothing,
    Base,
    Derived,
    Other
};

bool SendAs(TransitionTree& tree, StateTreeExecutionContext& context, const Guid& tag,
            Sent payload) noexcept {
    switch (payload) {
    case Sent::Nothing:
        return context.SendEvent(TagOf(tag));
    case Sent::Base:
        return Send(tree, context, tag, 1);
    case Sent::Derived:
        return Send<TestDerivedContextValue>(tree, context, tag, 1);
    case Sent::Other:
        return SendOther(tree, context, tag);
    }

    return false;
}

} // namespace

// 서술 태그와 같거나 그 하위인 event만 맞는다. 서술에 태그가 없으면 event 태그를 보지 않는다.
TEST(StateTreeEvents_TransitionTags) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode));
    REQUIRE(!transition.IsNull());
    struct Case {
        Guid sent;
        bool matches;
    };

    for (const Case& item :
         {Case{tree.mode, true}, Case{tree.fight, true}, Case{tree.game, false},
          Case{tree.other, false}, Case{UnknownTag, false}, Case{Guid{}, false}}) {
        CHECK(TicksTo(tree, item.matches ? "Root.B" : "Root.A",
                      [&](StateTreeExecutionContext& context) noexcept {
                          return Send(tree, context, item.sent, 1);
                      }));
    }

    // 사전에 없어도 같은 id면 맞는다.
    tree.Get<StateTreeTransition>(transition)->requiredEvent = EventDesc(UnknownTag);
    CHECK(TicksTo(tree, "Root.B", [&](StateTreeExecutionContext& context) noexcept {
        return context.SendEvent(TagOf(UnknownTag));
    }));

    // event가 없으면 그대로다.
    CHECK(tree.Ticks("Root.A"));
}

// payload는 서술의 형식이거나 파생이어야 한다. 태그와 형식이 다 있으면 둘 다 맞아야 한다.
TEST(StateTreeEvents_TransitionPayload) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode));
    REQUIRE(!transition.IsNull());
    const Guid base = BaseType();
    const Guid derived = GeneratedType<TestDerivedContextValue>::Id();
    struct Case {
        StateTreeEventDesc desc;
        Guid tag;
        Sent payload;
        bool matches;
    };

    const Case cases[] = {{EventDesc(Guid{}, base), tree.other, Sent::Base, true},
                          {EventDesc(Guid{}, base), Guid{}, Sent::Base, true},
                          {EventDesc(Guid{}, base), tree.other, Sent::Derived, true},
                          {EventDesc(Guid{}, base), tree.other, Sent::Other, false},
                          {EventDesc(Guid{}, base), tree.other, Sent::Nothing, false},
                          {EventDesc(Guid{}, derived), tree.other, Sent::Base, false},
                          {EventDesc(Guid{}, derived), tree.other, Sent::Derived, true},
                          {EventDesc(tree.mode, base), tree.mode, Sent::Base, true},
                          {EventDesc(tree.mode, base), tree.mode, Sent::Nothing, false},
                          {EventDesc(tree.mode, base), tree.mode, Sent::Other, false},
                          {EventDesc(tree.mode, base), tree.other, Sent::Base, false}};
    for (const Case& item : cases) {
        tree.Get<StateTreeTransition>(transition)->requiredEvent = item.desc;
        CHECK(TicksTo(tree, item.matches ? "Root.B" : "Root.A",
                      [&](StateTreeExecutionContext& context) noexcept {
                          return SendAs(tree, context, item.tag, item.payload);
                      }));
    }
}

// 맞는 event마다 보낸 순서로 condition을 보고, 처음 통과한 event만 소비한다.
TEST(StateTreeEvents_TransitionConditions) {
    for (const bool consume : {true, false}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle transition =
            OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode, BaseType(), consume));
        REQUIRE(RequireValue(tree, transition, "X", 2));
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.B", 1, 2, 3));
        CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 1, 2));
        CHECK(consume ? ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 3)
                      : ValuesAre(tree.log, "Left", TestCall::TestCondition, 1, 2, 3));

        // 모두 거부하면 아무것도 소비하지 않는다.
        CHECK(tree.Ticks("Root.A", 7, 8));
        CHECK(ValuesAre(tree.log, "X", TestCall::TestCondition, 7, 8));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition, 7, 8));
    }
}

// 요청이 소비한 event는 뒤의 더 높은 우선순위 요청이 덮어도 돌아오지 않는다(UE :5646).
TEST(StateTreeEvents_TransitionConsumeOverridden) {
    // 전환의 event다.
    {
        TransitionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!OnEvent(tree, tree.a, tree.c, EventDesc(tree.mode)).IsNull());
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b, Priority::High).IsNull());
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.B", 1));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition));
    }

    // 고른 상태의 필요 event다. 상태의 consumeEventOnSelect를 따른다.
    for (const bool consume : {true, false}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(RequireEvent(tree, tree.c, EventDesc(tree.mode, Guid{}, consume)));
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.c).IsNull());
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b, Priority::High).IsNull());
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.B", 1));
        CHECK(consume ? ValuesAre(tree.log, "Left", TestCall::TestCondition)
                      : ValuesAre(tree.log, "Left", TestCall::TestCondition, 1));
    }
}

// 잎의 전환을 먼저 본다. 잎이 event를 소비하면 뿌리의 더 높은 우선순위 전환도 그 event를 못 본다.
TEST(StateTreeEvents_TransitionOrder) {
    struct Case {
        bool leafPasses;
        bool leafConsumes;
        Priority rootPriority;
        const char* path;
    };

    for (const Case& item :
         {Case{true, true, Priority::Normal, "Root.B"},
          Case{true, false, Priority::Normal, "Root.B"},
          Case{false, true, Priority::Normal, "Root.C"}, Case{true, true, Priority::High, "Root.B"},
          Case{true, false, Priority::High, "Root.C"}}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle leaf =
            OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode, Guid{}, item.leafConsumes));
        REQUIRE(!tree.TransitionCondition(leaf, "Leaf", item.leafPasses).IsNull());
        REQUIRE(
            !OnEvent(tree, tree.root, tree.c, EventDesc(tree.mode), item.rootPriority).IsNull());
        CHECK(tree.Ticks(item.path, 1));
    }
}

// None 대상은 낮은 전환을 가리고 event를 소비한다. 완료 대상은 tree를 끝낸다.
TEST(StateTreeEvents_TransitionTargets) {
    {
        TransitionTree tree;
        REQUIRE(tree.ready);
        REQUIRE(
            !OnEvent(tree, tree.a, ObjectHandle{}, EventDesc(tree.mode), Priority::High).IsNull());
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
        REQUIRE(RecordRemaining(tree, tree.a, "Left", tree.mode));
        CHECK(tree.Ticks("Root.A", 1));
        CHECK(ValuesAre(tree.log, "Left", TestCall::TestCondition));
        CHECK(tree.Ticks("Root.B"));
    }

    for (const Type type : {Type::Succeeded, Type::Failed}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle transition = tree.Link(tree.a, Trigger::OnEvent, type);
        REQUIRE(!transition.IsNull());
        tree.Get<StateTreeTransition>(transition)->requiredEvent = EventDesc(tree.mode);
        ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        CHECK(run.context.Tick(0.1f) ==
              (type == Type::Succeeded ? Status::Succeeded : Status::Failed));
        CHECK(!run.data.Events().HasEvents());
    }
}

// 판정이 끝나면 쓰이지 않은 event도 사라진다. 판정 뒤 들어가기에서 보낸 event는 다음 판정이 본다 —
// 들어간 상태가 바로 끝나면 같은 Tick의 다음 판정이다.
TEST(StateTreeEvents_TransitionSentWhileEntering) {
    for (const bool completes : {false, true}) {
        TransitionTree tree;
        REQUIRE(tree.ready);
        CallbackOf onEnter([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                CHECK(Send(tree, context, tree.mode, EnterValue));
            }
        });
        const ObjectHandle task = tree.Task(tree.b, "BT");
        const ObjectHandle cTask = tree.Task(tree.c, "CT");
        REQUIRE(!task.IsNull() && !cTask.IsNull());
        tree.Get<ProbeTask>(task)->callback = &onEnter;
        tree.Get<ProbeTask>(task)->enterResult = completes ? Status::Succeeded : Status::Running;
        const StateTreeEventDesc desc = EventDesc(tree.mode, BaseType());
        REQUIRE(RequireEvent(tree, tree.c, desc));
        REQUIRE(FeedProbe<ProbeTask>(tree, StateId(tree, tree.c), cTask));
        REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
        REQUIRE(!OnEvent(tree, tree.b, tree.c, desc).IsNull());
        ExecRun run(tree.Build(), tree.scene.env.allocator, &tree.names.dictionary);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        REQUIRE(run.context.Tick(0.1f) == Status::Running);
        if (!completes) {
            CHECK(run.ActiveIs("Root.B"));
            CHECK(run.data.Events().Size() == 1);
            REQUIRE(run.context.Tick(0.1f) == Status::Running);
        }

        CHECK(run.ActiveIs("Root.C"));
        CHECK(!run.data.Events().HasEvents());
        CHECK(ValuesAre(tree.log, "CT", TestCall::EnterState, EnterValue));
        CHECK(run.context.Stop() == Status::Stopped);
    }
}

// 전환 task가 판정 중에 보낸 event를 같은 판정의 그 상태 전환이 본다.
TEST(StateTreeEvents_TransitionTaskSends) {
    TransitionTree tree;
    REQUIRE(tree.ready);
    CallbackOf onTrigger([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                             TestCall call) noexcept {
        if (call == TestCall::TriggerTransitions) {
            CHECK(Send(tree, context, tree.mode, 1));
        }
    });
    const ObjectHandle task = tree.Task(tree.a, "AT");
    REQUIRE(!task.IsNull());
    tree.Get<ProbeTask>(task)->shouldAffectTransitions = true;
    tree.Get<ProbeTask>(task)->callback = &onTrigger;
    REQUIRE(!OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode)).IsNull());
    CHECK(tree.Ticks("Root.B"));
}

} // namespace state_tree_events_transition_tests_file

} // namespace rocks::test
