#include "StateTreeEventTestSupport.h"

#include <Base/InitializerList.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// event와 Tick·Start 실행 시험이다(Docs/Design/StateTree 9.3·9.5·9.8·9.9절, SR3a): event가 있을
// 때만 도는 task, 노드의 event 순회와 소비, 태그 사전 확인, 대기열을 비우는 때, 보내기 실패.
namespace rocks::test {

namespace state_tree_events_tick_tests_file {

namespace {

using namespace state_tree_event_test;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;
using Loop = StateTreeLoopEvents;

constexpr uint32 Ticks = state_tree_exec_test::Calls(TestCall::Tick);
constexpr const char* NoDictionaryError =
    "State Tree ({Asset}) needs a tag dictionary to match tags ({Code})";
constexpr const char* EmptyEventError =
    "State Tree ({Asset}) an event with an invalid tag and payload has been sent, this is not "
    "allowed";
constexpr const char* TooManyError =
    "State Tree ({Asset}) too many events sent, dropping event {Tag}";
constexpr const char* SendFailedError = "State Tree ({Asset}) event {Tag} can't be sent: {Code}";
constexpr const char* NoTemplateWarning = "State Tree execution context has no template";

// event가 있을 때만 도는 probe task를 더한다.
bool OnlyOnEvents(EventScene& exec, ObjectHandle state, StringView name) noexcept {
    ProbeTask* task = exec.Get<ProbeTask>(exec.Task(state, name));
    if (task == nullptr) {
        return false;
    }

    task->shouldCallTick = false;
    task->shouldCallTickOnlyOnEvents = true;
    return true;
}

} // namespace

// ShouldCallTick이 거짓이고 ShouldCallTickOnlyOnEvents가 참인 task는 event가 있을 때만 돈다.
TEST(StateTreeEvents_TickOnlyOnEvents) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    REQUIRE(OnlyOnEvents(exec, ObjectHandle{}, "GT"));
    REQUIRE(OnlyOnEvents(exec, root, "RT"));
    REQUIRE(!exec.Task(a, "AT").IsNull() && OnlyOnEvents(exec, a, "AT2"));
    const auto send = [&](StateTreeExecutionContext& context) noexcept {
        return Send(exec, context, exec.mode, 1);
    };
    const auto nothing = [](StateTreeExecutionContext&) noexcept { return true; };
    CHECK(TicksTo(exec, "Root.A", nothing));
    CHECK(CallsAre(exec.log, "AT.Tick", Ticks));
    CHECK(TicksTo(exec, "Root.A", send));
    CHECK(CallsAre(exec.log, "GT.Tick RT.Tick AT.Tick AT2.Tick", Ticks));
}

// 부르는 순간의 대기열을 본다: 앞 task가 보내면 같은 Tick의 뒤 task가 돌고, 앞에 있던 task는 돌지
// 않는다. 판정이 대기열을 비우므로 다음 Tick에도 남지 않는다.
TEST(StateTreeEvents_TickSentByEarlierTask) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    CallbackOf onTick([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                          TestCall call) noexcept {
        if (call == TestCall::Tick) {
            CHECK(Send(exec, context, exec.mode, 1));
        }
    });
    REQUIRE(OnlyOnEvents(exec, ObjectHandle{}, "GT") && OnlyOnEvents(exec, root, "R1"));
    const ObjectHandle sender = exec.Task(root, "R2");
    REQUIRE(!sender.IsNull());
    exec.Get<ProbeTask>(sender)->callback = &onTick;
    REQUIRE(OnlyOnEvents(exec, root, "R3") && OnlyOnEvents(exec, a, "AT"));
    ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    for (uint32 tick = 0; tick < 2; ++tick) {
        exec.log.Clear();
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(CallsAre(exec.log, "R2.Tick R3.Tick AT.Tick", Ticks));
        CHECK(!run.data.Events().HasEvents());
    }

    CHECK(run.context.Stop() == Status::Stopped);
}

// 노드가 event를 돌며 소비하거나 멈춘다. 도는 동안 보낸 것은 보지 않는다. 소비한 event는 전환이
// 보지 않는다.
TEST(StateTreeEvents_TickForEachEvent) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    REQUIRE(!exec.Child(root, "B").IsNull());
    CallbackOf onTick([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                          TestCall call) noexcept {
        if (call != TestCall::Tick) {
            return;
        }

        int32 visited = 0;
        StateTreeSharedEvent consumed;
        context.ForEachEvent([&](const StateTreeSharedEvent& event) noexcept {
            const TestContextValue* const payload = event->payload.Get<TestContextValue>();
            visited = visited * 10 + payload->value;
            if (payload->value == 1) {
                CHECK(Send(exec, context, exec.mode, 5));
            }

            if (payload->value == 2) {
                consumed = event;
                return Loop::Consume;
            }

            return Loop::Next;
        });
        CHECK(visited == 123);
        CHECK(consumed.Get() != nullptr && !context.ConsumeEvent(consumed));

        visited = 0;
        context.ForEachEvent([&](const StateTreeSharedEvent& event) noexcept {
            visited = visited * 10 + event->payload.Get<TestContextValue>()->value;
            consumed = event;
            return visited == 13 ? Loop::Break : Loop::Next;
        });
        CHECK(visited == 13);
        CHECK(context.ConsumeEvent(consumed) && !context.ConsumeEvent(consumed));
    });
    const ObjectHandle task = exec.Task(a, "AT");
    REQUIRE(!task.IsNull());
    exec.Get<ProbeTask>(task)->callback = &onTick;
    REQUIRE(RecordRemaining(exec, a, "Left", exec.mode));
    CHECK(TicksTo(exec, "Root.A", [&](StateTreeExecutionContext& context) noexcept {
        return Send(exec, context, exec.mode, 1) && Send(exec, context, exec.mode, 2) &&
               Send(exec, context, exec.mode, 3);
    }));
    CHECK(ValuesAre(exec.log, "Left", TestCall::TestCondition, 1, 5));
}

// 태그가 있는 서술은 사전이 있어야 한다. 없으면 Start와 Tick이 Error 뒤 실패하고 실행 상태를 바꾸지
// 않는다.
TEST(StateTreeEvents_StartNeedsDictionary) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    REQUIRE(!exec.Task(root, "RT").IsNull());
    const ObjectHandle transition = OnEvent(exec, a, b, EventDesc(exec.mode));
    REQUIRE(!transition.IsNull());
    const SharedPtr<const StateTreeTemplate> templ = exec.Build();
    REQUIRE(templ.Get() != nullptr);
    {
        ExecRun run(templ, exec.scene.env.allocator);
        REQUIRE(run.ready);
        CHECK(run.context.Start() == Status::Failed);
        CHECK(run.context.RunStatus() == Status::Unset);
        CHECK(run.ActiveIs(""));
        CHECK(exec.log.Size() == 0);
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 1);
    }

    {
        ExecRun run(templ, exec.scene.env.allocator, &exec.names.dictionary);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        exec.log.Clear();
        REQUIRE(Send(exec, run.context, exec.mode, 1));
        StateTreeExecutionContext bare(run.data);
        CHECK(bare.Tick(0.1f) == Status::Failed);
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 2);
        CHECK(exec.log.Size() == 0);
        CHECK(run.context.RunStatus() == Status::Running);
        CHECK(run.data.Events().Size() == 1);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(run.ActiveIs("Root.B"));
        // 멈추기와 다시 시작하기도 나가기 콜백을 부르므로 사전이 있어야 한다.
        CHECK(bare.Stop() == Status::Failed && bare.Start() == Status::Failed);
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 4);
        CHECK(bare.RunStatus() == Status::Running && run.ActiveIs("Root.B"));
        // 약한 문맥은 만든 문맥의 것을 쓴다.
        CHECK(!bare.MakeWeakExecutionContext().Run([](StateTreeExecutionContext&) noexcept {}));
        CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 5);
        CHECK(run.context.Stop() == Status::Stopped);
        // 멈춘 뒤에는 부를 콜백이 없다.
        CHECK(bare.Stop() == Status::Unset);
        CHECK(bare.MakeWeakExecutionContext().Run([](StateTreeExecutionContext&) noexcept {}));
    }

    // payload 형식만 보는 서술은 사전이 필요 없다.
    exec.Get<StateTreeTransition>(transition)->requiredEvent =
        EventDesc(Guid{}, GeneratedType<TestContextValue>::Id());
    ExecRun run(exec.Build(), exec.scene.env.allocator);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    REQUIRE(Send(exec, run.context, exec.mode, 1));
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(logs.Count(LogLevel::Error, NoDictionaryError) == 5);
    CHECK(run.context.Stop() == Status::Stopped);
}

// 실행 중이 아니어도 보낼 수 있지만 Start와 Stop이 비운다. Start의 들어가기에서 보낸 event는 첫
// Tick의 판정이 본다.
TEST(StateTreeEvents_StartClearsEvents) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    bool sendOnEnter = false;
    CallbackOf onEnter([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                           TestCall call) noexcept {
        if (call == TestCall::EnterState && sendOnEnter) {
            CHECK(Send(exec, context, exec.mode, 1));
        }
    });
    const ObjectHandle task = exec.Task(root, "RT");
    REQUIRE(!task.IsNull());
    exec.Get<ProbeTask>(task)->callback = &onEnter;
    REQUIRE(!OnEvent(exec, a, b, EventDesc(exec.mode)).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
    REQUIRE(run.ready);
    CHECK(Send(exec, run.context, exec.mode, 1));
    CHECK(run.data.Events().Size() == 1);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(!run.data.Events().HasEvents());
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.A"));

    CHECK(Send(exec, run.context, exec.mode, 1));
    CHECK(run.context.Stop() == Status::Stopped);
    CHECK(!run.data.Events().HasEvents());

    sendOnEnter = true;
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(run.data.Events().Size() == 1);
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// Start가 고른 상태의 필요 event는 소비하지 않는다. 첫 Tick의 전환이 같은 event를 쓴다.
TEST(StateTreeEvents_StartKeepsSelectedEvent) {
    EventScene exec;
    REQUIRE(exec.Ready());
    const ObjectHandle root = exec.Root("Root");
    const ObjectHandle a = exec.Child(root, "A");
    const ObjectHandle b = exec.Child(root, "B");
    CallbackOf onEnter([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                           TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            CHECK(Send(exec, context, exec.mode, 1));
        }
    });
    const ObjectHandle global = exec.Task(ObjectHandle{}, "GT");
    REQUIRE(!global.IsNull());
    exec.Get<ProbeTask>(global)->callback = &onEnter;
    REQUIRE(RequireEvent(exec, a, EventDesc(exec.mode)));
    REQUIRE(!OnEvent(exec, a, b, EventDesc(exec.mode)).IsNull());
    ExecRun run(exec.Build(), exec.scene.env.allocator, &exec.names.dictionary);
    REQUIRE(run.ready);
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.ActiveIs("Root.A"));
    CHECK(run.data.Events().Size() == 1);
    CHECK(run.context.Tick(0.1f) == Status::Running);
    CHECK(run.ActiveIs("Root.B"));
    CHECK(run.context.Stop() == Status::Stopped);
}

// 넣지 못한 event는 거짓과 로그를 남기고 버린다. tree는 계속한다.
TEST(StateTreeEvents_StartSendFailures) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    EventScene exec;
    REQUIRE(exec.Ready());
    REQUIRE(!exec.Task(exec.Root("Root"), "RT").IsNull());
    {
        StateTreeInstanceData empty(exec.scene.env.allocator);
        StateTreeExecutionContext context(empty);
        CHECK(!context.SendEvent(TagOf(exec.mode)));
        CHECK(logs.Count(LogLevel::Warning, NoTemplateWarning) == 1);
        CHECK(!empty.Events().HasEvents());
    }

    state_tree_test::TreeLiveAllocator allocator(exec.scene.env.allocator);
    {
        ExecRun run(exec.Build(), allocator);
        REQUIRE(run.ready);
        REQUIRE(run.context.Start() == Status::Running);
        CHECK(!run.context.SendEvent(tags::Tag{}));
        CHECK(logs.Count(LogLevel::Error, EmptyEventError) == 1);

        // event 값과 대기열 배열의 할당을 하나씩 실패시킨다.
        uint64 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            allocator.FailOnce(attempt);
            const bool sent = run.context.SendEvent(TagOf(exec.mode));
            allocator.FailFrom(0);
            if (sent) {
                break;
            }

            ++failures;
            CHECK(!run.data.Events().HasEvents());
        }

        CHECK(failures == 2);
        CHECK(logs.Count(LogLevel::Error, SendFailedError) == failures);

        while (run.data.Events().Size() < StateTreeMaxQueuedEvents) {
            REQUIRE(run.context.SendEvent(TagOf(exec.mode)));
        }

        CHECK(!run.context.SendEvent(TagOf(exec.mode)));
        CHECK(logs.Count(LogLevel::Error, TooManyError) == 1);
        CHECK(run.data.Events().Size() == StateTreeMaxQueuedEvents);
        CHECK(run.context.Tick(0.1f) == Status::Running);
        CHECK(!run.data.Events().HasEvents());
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

} // namespace state_tree_events_tick_tests_file

} // namespace rocks::test
