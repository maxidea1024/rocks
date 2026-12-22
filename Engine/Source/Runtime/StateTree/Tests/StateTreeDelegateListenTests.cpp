#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>

// delegate 듣기 시험이다(Docs/Design/StateTree 9.12절, SR3c): 부르는 순서, 알리는 동안 묶고 풀기,
// 상태 수명, 콜백 안의 문맥, 콜백 밖 호출, 할당 실패.
namespace rocks::test {

namespace state_tree_delegate_listen_tests_file {

namespace {

using namespace state_tree_delegate_test;
using Status = StateTreeRunStatus;
using Trigger = StateTreeTransitionTrigger;

constexpr usize ManyCount = 32;
// 실패할 할당 순번을 늘려 가는 상한이다.
constexpr uint64 MaxFailureAttempts = 64;
constexpr const char* OutsideError =
    "State Tree ({Asset}) BroadcastDelegate was called outside a node callback";
constexpr const char* NotProcessedError =
    "State Tree ({Asset}) FinishTask was called for task '{Node}' that is not being processed";

// Root(task RT){A, B}다. RT는 Tick마다 first를 알린다.
struct ListenTree : DelegateScene {
    ListenTree() noexcept : broadcast(BroadcastFirst{}) {
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        source = Add(root, "RT", &broadcast);
        ready = Ready() && !a.IsNull() && !b.IsNull() && source != Guid{};
    }

    struct BroadcastFirst {
        void operator()(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                        TestCall call) const noexcept {
            if (call == TestCall::Tick) {
                context.BroadcastDelegate(DelegatesOf(context, node).first);
            }
        }
    };

    // state에 RT.first를 듣는 task를 더한다.
    Guid Hearing(ObjectHandle state, StringView name, PropertyRefCallback& callback) noexcept {
        const Guid id = Add(state, name, &callback);
        return id != Guid{} && Listen(source, "first", id) ? id : Guid{};
    }

    CallbackOf<BroadcastFirst> broadcast;
    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    Guid source;
    bool ready = false;
};

// 들어갈 때 listener에 trace에 mark를 적는 콜백을 묶는다.
class Marking final : public PropertyRefCallback {
public:
    Marking(Trace& trace, char mark) noexcept : trace_(trace), mark_(mark) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call == TestCall::EnterState) {
            CHECK(context.BindDelegate(DelegatesOf(context, node).listener, Mark(trace_, mark_)));
        }
    }

    static StateTreeDelegateCallback Mark(Trace& trace, char mark) noexcept {
        return StateTreeDelegateCallback::CreateLambda(
            [&trace, mark](StateTreeExecutionContext&) noexcept { trace.Add(mark); });
    }

private:
    Trace& trace_;
    char mark_;
};

// 들어갈 때 listener에 콜백을 묶는다. 콜백은 call(context, node)을 부른다.
template <class F>
class Hears final : public PropertyRefCallback {
public:
    explicit Hears(F call) noexcept : call_(Move(call)) {
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call != TestCall::EnterState) {
            return;
        }

        CHECK(context.BindDelegate(
            DelegatesOf(context, node).listener,
            StateTreeDelegateCallback::CreateLambda(
                [this, &node](StateTreeExecutionContext& now) noexcept { call_(now, node); })));
    }

private:
    F call_;
};

} // namespace

// 같은 dispatcher를 듣는 콜백은 묶은 순서로 바로 불린다.
TEST(StateTreeDelegate_ListenConcurrent) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    Marking first(trace, 'a');
    Marking second(trace, 'b');
    REQUIRE(tree.Hearing(tree.a, "T1", first) != Guid{});
    REQUIRE(tree.Hearing(tree.a, "T2", second) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(trace.Is(""));
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("ab"));
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("abab"));
    CHECK(run.Stops());
}

// 나간 상태의 콜백은 불리지 않는다. 다시 들어가 묶어도 한 번만 불린다.
TEST(StateTreeDelegate_ListenExclusive) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    Marking first(trace, 'a');
    Marking second(trace, 'b');
    REQUIRE(tree.Hearing(tree.a, "T1", first) != Guid{});
    REQUIRE(tree.Hearing(tree.b, "T2", second) != Guid{});
    REQUIRE(!tree.Goto(tree.a, Trigger::OnTick, tree.b).IsNull());
    REQUIRE(!tree.Goto(tree.b, Trigger::OnTick, tree.a).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.B") && run.Ticks("Root.A") && run.Ticks("Root.B"));
    CHECK(trace.Is("aba"));
    CHECK(run.Stops());
}

// 콜백이 다른 dispatcher나 같은 dispatcher를 다시 알릴 수 있다. 안쪽 알리기가 먼저 끝난다.
TEST(StateTreeDelegate_ListenRebroadcast) {
    {
        ListenTree tree;
        REQUIRE(tree.ready);
        Trace trace;
        Hears middle(
            [&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node) noexcept {
                trace.Add('m');
                context.BroadcastDelegate(DelegatesOf(context, node).second);
                trace.Add('n');
            });
        Marking last(trace, 'z');
        const Guid from = tree.Hearing(tree.a, "T1", middle);
        const Guid to = tree.Add(tree.a, "T2", &last);
        REQUIRE(from != Guid{} && to != Guid{} && tree.Listen(from, "second", to));
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.Ticks("Root.A"));
        CHECK(trace.Is("mzn"));
        CHECK(run.Stops());
    }

    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    DelegateRun* running = nullptr;
    uint32 depth = 0;
    Hears nested([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&) noexcept {
        trace.Add('a');
        if (depth == 0) {
            ++depth;
            context.BroadcastDelegate(InstanceOf<DelegateData>(*running, tree.source)->first);
            --depth;
        }
    });
    Marking second(trace, 'b');
    REQUIRE(tree.Hearing(tree.a, "T1", nested) != Guid{});
    REQUIRE(tree.Hearing(tree.a, "T2", second) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    running = &run;
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("aabb"));
    CHECK(run.Stops());
}

// 콜백 안에서 자기를 풀 수 있다. 풀린 콜백은 끝까지 돌고 다음부터 불리지 않는다.
TEST(StateTreeDelegate_ListenSelfRemoval) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    Hears once([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node) noexcept {
        context.UnbindDelegate(DelegatesOf(context, node).listener);
        trace.Add('a');
    });
    Marking second(trace, 'b');
    REQUIRE(tree.Hearing(tree.a, "T1", once) != Guid{});
    REQUIRE(tree.Hearing(tree.a, "T2", second) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A") && run.Ticks("Root.A"));
    CHECK(trace.Is("abb"));
    CHECK(run.Stops());
}

// 앞 콜백이 뒤 콜백을 풀면 이번 알리기부터 불리지 않는다.
TEST(StateTreeDelegate_ListenRemoveOther) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    DelegateRun* running = nullptr;
    Guid removed;
    Hears remover([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&) noexcept {
        trace.Add('a');
        context.UnbindDelegate(InstanceOf<DelegateData>(*running, removed)->listener);
    });
    Marking second(trace, 'b');
    Marking third(trace, 'c');
    REQUIRE(tree.Hearing(tree.a, "T1", remover) != Guid{});
    removed = tree.Hearing(tree.a, "T2", second);
    REQUIRE(removed != Guid{} && tree.Hearing(tree.a, "T3", third) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    running = &run;
    CHECK(run.Ticks("Root.A") && run.Ticks("Root.A"));
    CHECK(trace.Is("acac"));
    CHECK(run.Stops());
}

// 알리는 동안 묶은 콜백은 다음 알리기부터 불린다. 같은 listener를 다시 묶으면 앞의 것을 바꾼다.
TEST(StateTreeDelegate_ListenBindInside) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    Hears rebinding(
        [&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node) noexcept {
            const DelegateData& data = DelegatesOf(context, node);
            trace.Add('a');
            CHECK(context.BindDelegate(data.listener, Marking::Mark(trace, 'x')));
            CHECK(context.BindDelegate(data.other, Marking::Mark(trace, 'y')));
        });
    Marking second(trace, 'b');
    const Guid first = tree.Hearing(tree.a, "T1", rebinding);
    REQUIRE(first != Guid{} && tree.Listen(tree.source, "first", first, "other"));
    REQUIRE(tree.Hearing(tree.a, "T2", second) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("ab"));
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("abbxy"));
    CHECK(run.Stops());
}

// 전역 task도 알리고 듣는다. 전역 콜백은 상태가 바뀌어도 남고, 새로 시작하면 처음부터다.
TEST(StateTreeDelegate_ListenGlobal) {
    DelegateScene tree;
    REQUIRE(tree.Ready());
    Trace trace;
    ListenTree::BroadcastFirst broadcast;
    CallbackOf source(broadcast);
    Marking global(trace, 'g');
    Marking local(trace, 'l');
    const Guid from = tree.Add(ObjectHandle{}, "G1", &source);
    const Guid to = tree.Add(ObjectHandle{}, "G2", &global);
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const ObjectHandle b = tree.Child(root, "B");
    const Guid inA = tree.Add(a, "T", &local);
    // 켜진 상태 task가 없으면 Tick이 상태를 끝낸다.
    REQUIRE(tree.Add(root, "RT") != Guid{});
    REQUIRE(from != Guid{} && tree.Listen(from, "first", to) && tree.Listen(from, "first", inA));
    REQUIRE(!tree.Goto(a, Trigger::OnTick, b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.B") && run.Ticks("Root.B"));
    CHECK(trace.Is("glg"));
    REQUIRE(run.context.Start() == Status::Running);
    trace.Clear();
    CHECK(run.Ticks("Root.B"));
    CHECK(trace.Is("gl"));
    CHECK(run.Stops());
}

// 먼저 나간 task는 뒤에 나가는 task의 알림을 받지 않는다(UE ListeningToDelegateOnExit).
TEST(StateTreeDelegate_ListenOnExit) {
    DelegateScene tree;
    REQUIRE(tree.Ready());
    Trace trace;
    CallbackOf source([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                          TestCall call) noexcept {
        if (call == TestCall::ExitState) {
            trace.Add('x');
            context.BroadcastDelegate(DelegatesOf(context, node).first);
        }
    });
    Marking same(trace, 's');
    Marking child(trace, 'c');
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const Guid from = tree.Add(root, "T1", &source);
    const Guid sameState = tree.Add(root, "T2", &same);
    const Guid childState = tree.Add(a, "T3", &child);
    REQUIRE(from != Guid{} && tree.Listen(from, "first", sameState) &&
            tree.Listen(from, "first", childState));
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A"));
    CHECK(run.Stops());
    CHECK(trace.Is("x"));
}

// listener가 많아도 모두 묶은 순서로 한 번씩 불린다.
TEST(StateTreeDelegate_ListenMany) {
    ListenTree tree;
    REQUIRE(tree.ready);
    for (usize index = 0; index < ManyCount; ++index) {
        REQUIRE(tree.values.links.TryPushBack(DelegateLinkData{}));
    }

    usize called = 0;
    bool ordered = true;
    CallbackOf listening([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                             TestCall call) noexcept {
        if (call != TestCall::EnterState) {
            return;
        }

        const DelegateData& data = DelegatesOf(context, node);
        for (usize index = 0; index < ManyCount; ++index) {
            CHECK(context.BindDelegate(
                data.links[index].listener,
                StateTreeDelegateCallback::CreateLambda(
                    [&called, &ordered, index](StateTreeExecutionContext&) noexcept {
                        ordered = ordered && called % ManyCount == index;
                        ++called;
                    })));
        }
    });
    const Guid id = tree.Add(tree.a, "T", &listening);
    REQUIRE(id != Guid{});
    const StateTreeBindingSegment from[] = {tree.Field("first")};
    for (usize index = 0; index < ManyCount; ++index) {
        const StateTreeBindingSegment to[] = {tree.Field("links", static_cast<int32>(index)),
                                              tree.LinkField("listener")};
        REQUIRE(BindPath(tree, tree.source, Segments(from), id, Segments(to)));
    }

    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.A") && run.Ticks("Root.A"));
    CHECK(ordered && called == ManyCount * 2);
    CHECK(run.Stops());
}

// 이어지지 않은 양쪽은 조용히 아무 일도 하지 않는다. 콜백 밖에서는 묶거나 알릴 수 없고, 풀기는
// 된다.
TEST(StateTreeDelegate_ListenUnboundAndOutside) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    CallbackOf unbound([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                           TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            const DelegateData& data = DelegatesOf(context, node);
            CHECK(context.BindDelegate(data.listener, Marking::Mark(trace, 'u')));
            context.BroadcastDelegate(data.first);
            context.UnbindDelegate(data.listener);
        }
    });
    Marking bound(trace, 'b');
    REQUIRE(tree.Add(tree.a, "T1", &unbound) != Guid{});
    const Guid id = tree.Hearing(tree.a, "T2", bound);
    REQUIRE(id != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(logs.logs.Pump());
    CHECK(logs.capture.count == 0);
    const DelegateData& data = *InstanceOf<DelegateData>(run, id);
    const Result<void> outside = run.context.BindDelegate(data.listener, Marking::Mark(trace, 'o'));
    CHECK(!outside && outside.Error() == ErrorCode::NotReady);
    run.context.BroadcastDelegate(InstanceOf<DelegateData>(run, tree.source)->first);
    CHECK(logs.Count(LogLevel::Error, OutsideError) == 1);
    CHECK(trace.Is(""));
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("b"));
    run.context.UnbindDelegate(data.listener);
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("b"));
    CHECK(run.Stops());
}

// 콜백 안의 지금 노드는 묶은 노드다. 그 task를 끝낼 수 있고, 부른 뒤에는 알린 노드로 돌아온다.
TEST(StateTreeDelegate_CallbackFinishTask) {
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    DelegateScene tree;
    REQUIRE(tree.Ready());
    const auto finish = [](StateTreeExecutionContext& context,
                           const StateTreeRuntimeNode& node) noexcept {
        context.FinishTask(static_cast<const StateTreeRuntimeTask&>(node),
                           StateTreeFinishTaskType::Succeeded);
    };
    const StateTreeRuntimeNode* source = nullptr;
    CallbackOf broadcast([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                             TestCall call) noexcept {
        if (call == TestCall::Tick) {
            source = &node;
            context.BroadcastDelegate(DelegatesOf(context, node).first);
            // 지금 노드가 알린 노드로 돌아왔다.
            finish(context, node);
        }
    });
    Hears finishing(
        [&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node) noexcept {
            ++DelegatesOf(context, node).count;
            finish(context, node);
            CHECK(source != nullptr && source != &node);
        });
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const ObjectHandle b = tree.Child(root, "B");
    tree.Get<StateTreeState>(a)->tasksCompletion = StateTreeTaskCompletionType::All;
    const Guid from = tree.Add(a, "T1", &broadcast);
    const Guid to = tree.Add(a, "T2", &finishing);
    REQUIRE(from != Guid{} && tree.Listen(from, "first", to));
    REQUIRE(!tree.Goto(a, Trigger::OnStateSucceeded, b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.Ticks("Root.B"));
    CHECK(logs.Count(LogLevel::Error, NotProcessedError) == 0);
    CHECK(run.Stops());
}

// 콜백 안에서 전환을 요청하면 같은 Tick에 처리한다.
TEST(StateTreeDelegate_CallbackRequestTransition) {
    ListenTree tree;
    REQUIRE(tree.ready);
    StateTreeStateHandle target;
    Hears requesting([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&) noexcept {
        context.RequestTransition(target);
    });
    REQUIRE(tree.Hearing(tree.a, "T", requesting) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    target = state_tree_exec_test::StateNamed(*run.data.Template(), "B");
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// 콜백 안의 Stop은 Tick 끝으로 미룬다. 묶은 콜백은 모두 사라지고 새 실행에서 불리지 않는다.
TEST(StateTreeDelegate_CallbackStop) {
    ListenTree tree;
    REQUIRE(tree.ready);
    Trace trace;
    bool bind = true;
    CallbackOf stopping([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                            TestCall call) noexcept {
        if (call != TestCall::EnterState || !bind) {
            return;
        }

        CHECK(context.BindDelegate(DelegatesOf(context, node).listener,
                                   StateTreeDelegateCallback::CreateLambda(
                                       [&trace](StateTreeExecutionContext& now) noexcept {
                                           trace.Add('s');
                                           static_cast<void>(now.Stop());
                                       })));
    });
    REQUIRE(tree.Hearing(tree.a, "T", stopping) != Guid{});
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.context.Tick(Step) == Status::Stopped);
    CHECK(trace.Is("s"));
    bind = false;
    REQUIRE(run.context.Start() == Status::Running);
    CHECK(run.Ticks("Root.A"));
    CHECK(trace.Is("s"));
    CHECK(run.Stops());
}

// 묶기가 실패하면 그 오류를 돌려주고 앞 콜백은 남는다. frame을 만들지 못한 실행은 새지 않는다.
TEST(StateTreeDelegate_AllocationFailure) {
    ListenTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = tree.OnDelegate(tree.a, tree.b);
    REQUIRE(tree.Hear(transition, tree.source, "second"));
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    Trace trace;
    bool fail = false;
    CallbackOf binding([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                           TestCall call) noexcept {
        const StateTreeDelegateListener& listener = DelegatesOf(context, node).listener;
        if (call == TestCall::EnterState) {
            static_cast<void>(context.BindDelegate(listener, Marking::Mark(trace, 'a')));
        } else if (call == TestCall::Tick && fail) {
            allocator.FailFrom(1);
            const Result<void> bound = context.BindDelegate(listener, Marking::Mark(trace, 'z'));
            allocator.FailFrom(0);
            CHECK(!bound && bound.Error() == ErrorCode::OutOfMemory);
        }
    });
    REQUIRE(tree.Hearing(tree.a, "T", binding) != Guid{});
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    {
        ExecRun run(templ, allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        fail = true;
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(run.context.Tick(Step) == Status::Running);
        CHECK(trace.Is("aa"));
        CHECK(run.context.Stop() == Status::Stopped);
        fail = false;
    }

    CHECK(allocator.live == 0);
    uint64 attempt = 1;
    for (; attempt <= MaxFailureAttempts; ++attempt) {
        state_tree_test::TreeLogs logs(LogLevel::Error);
        LogInstallScope installed(logs.logs);
        bool complete = false;
        {
            ExecRun run(templ, allocator, &tree.names.dictionary);
            REQUIRE(run.ready);
            allocator.FailFrom(attempt);
            static_cast<void>(run.context.Start());
            complete = allocator.attempts < attempt;
            allocator.FailFrom(0);
            static_cast<void>(run.context.Stop());
        }

        CHECK(allocator.live == 0);
        if (complete) {
            break;
        }
    }

    CHECK(attempt > 1 && attempt <= MaxFailureAttempts);
}

} // namespace state_tree_delegate_listen_tests_file

} // namespace rocks::test
