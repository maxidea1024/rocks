#include "StateTreeDelegateTestSupport.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>

// 일정 tick 시험이다(Docs/Design/StateTree 9.13절, SR3d2): NextScheduledTick의 우선순위, 노드의
// 요청, 깨우기, 상태의 tick 간격 컴파일.
namespace rocks::test {

namespace state_tree_schedule_tests_file {

namespace {

using namespace state_tree_delegate_test;
using state_tree_binding_test::BindingValues;
using Reason = StateTreeTickReason;
using Status = StateTreeRunStatus;
using Tick = StateTreeScheduledTick;
using Trigger = StateTreeTransitionTrigger;

constexpr uint32 MaxWakes = 8;
constexpr const char* BadRateError = "State Tree ({Asset}) state ({State}): custom tick rate "
                                     "{Value} has to be finite and not negative";
constexpr const char* BadTimeError = "Scheduled tick time {Value} has to be finite and not "
                                     "negative. The tree runs in the next frame";
constexpr const char* RateNotUsedWarning =
    "State Tree ({Asset}) state ({State}): custom tick rate is not used because the schema does "
    "not allow scheduled ticks";

// 깨운 까닭을 부른 순서로 적는다.
class Wakes final : public StateTreeTickScheduler {
public:
    void ScheduleNextTick(StateTreeTickReason reason) noexcept override {
        if (count < MaxWakes) {
            reasons[count] = reason;
        }

        ++count;
    }

    // 지금까지 reason 하나로만 깨웠는지 보고 지운다.
    bool Took(StateTreeTickReason reason) noexcept {
        const bool took = count == 1 && reasons[0] == reason;
        count = 0;
        return took;
    }

    StateTreeTickReason reasons[MaxWakes]{};
    uint32 count = 0;
};

// Root(task RT){A(task AT), B(task BT)}다. 일정 tick을 허락하고 어느 task도 Tick을 바라지 않는다.
struct ScheduleTree : DelegateScene {
    ScheduleTree() noexcept {
        scene.Schema(tree)->allowScheduledTick = true;
        root = Root("Root");
        a = Child(root, "A");
        b = Child(root, "B");
        rootTask = Quiet(root, "RT");
        aTask = Quiet(a, "AT");
        bTask = Quiet(b, "BT");
        ready = Ready() && !a.IsNull() && !b.IsNull() && !rootTask.IsNull() && !aTask.IsNull() &&
                !bTask.IsNull();
    }

    // Tick을 바라지 않는 probe task다(state가 비면 전역).
    ObjectHandle Quiet(ObjectHandle state, StringView name) noexcept {
        const ObjectHandle task = Task(state, name);
        if (!task.IsNull()) {
            Get<ProbeTask>(task)->shouldCallTick = false;
        }

        return task;
    }

    void Rate(ObjectHandle state, float seconds) noexcept {
        Get<StateTreeState>(state)->hasCustomTickRate = true;
        Get<StateTreeState>(state)->customTickRate = seconds;
    }

    ObjectHandle root;
    ObjectHandle a;
    ObjectHandle b;
    ObjectHandle rootTask;
    ObjectHandle aTask;
    ObjectHandle bTask;
    bool ready = false;
};

StateTreeStateHandle StateIn(const DelegateRun& run, StringView name) noexcept {
    return state_tree_exec_test::StateNamed(*run.data.Template(), name);
}

} // namespace

// 요청 값의 만들기다. 0은 다음 frame이고, 음수나 유한하지 않은 시간은 Error 뒤 다음 frame이다.
TEST(StateTreeSchedule_Values) {
    CHECK(Tick().IsSleep() && Tick::Sleeping() == Tick());
    CHECK(Tick::EveryFrame(Reason::Forced).IsEveryFrame());
    CHECK(Tick::NextFrame().IsNextFrame() && Tick::NextFrame().Reason() == Reason::None);
    const Tick after = Tick::After(0.5f, Reason::DelayedTransition);
    CHECK(after.IsAfter() && after.Seconds() == 0.5f);
    CHECK(after.Reason() == Reason::DelayedTransition);
    CHECK(after.WithReason(Reason::Event) == Tick::After(0.5f, Reason::Event));
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    CHECK(Tick::After(0.0f, Reason::Event) == Tick::NextFrame(Reason::Event));
    CHECK(logs.Count(LogLevel::Error, BadTimeError) == 0);
    uint32 bad = 0;
    for (const float seconds : {-1.0f, platform::PlatformMath::Infinity<float>(),
                                platform::PlatformMath::QuietNaN<float>()}) {
        CHECK(Tick::After(seconds, Reason::Event) == Tick::NextFrame(Reason::Event));
        ++bad;
        CHECK(logs.Count(LogLevel::Error, BadTimeError) == bad);
    }
}

// 돌고 있지 않으면 자고, 스키마가 허락하지 않으면 늘 돈다. 할 일이 없으면 잔다.
TEST(StateTreeSchedule_NextBasics) {
    for (const bool allowed : {true, false}) {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        tree.scene.Schema(tree.tree)->allowScheduledTick = allowed;
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.data.Template()->IsScheduledTickAllowed() == allowed);
        const Tick idle = allowed ? Tick::Sleeping() : Tick::EveryFrame(Reason::Forced);
        CHECK(run.context.NextScheduledTick() == idle);
        CHECK(run.Ticks("Root.A"));
        CHECK(run.context.NextScheduledTick() == idle);
        // 미룬 Stop은 스키마와 상관없이 다음 frame이다.
        CHECK(run.context.MakeWeakExecutionContext().Run(
            [](StateTreeExecutionContext& context) noexcept {
                static_cast<void>(context.Stop());
            }));
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::StopRequest));
        CHECK(run.context.Tick(Step) == Status::Stopped);
        CHECK(run.context.NextScheduledTick().IsSleep());
    }

    ScheduleTree tree;
    StateTreeInstanceData data(tree.scene.env.allocator);
    CHECK(StateTreeExecutionContext(data).NextScheduledTick().IsSleep());
}

// Tick을 바라는 task다. event가 있을 때만 도는 task는 event가 있을 때만이다.
TEST(StateTreeSchedule_NextTasks) {
    enum class Place : uint8 {
        Global,
        Root,
        Leaf,
        Inactive
    };

    for (const Place place : {Place::Global, Place::Root, Place::Leaf, Place::Inactive}) {
        for (const bool onlyOnEvents : {false, true}) {
            ScheduleTree tree;
            REQUIRE(tree.ready);
            const ObjectHandle state = place == Place::Global ? ObjectHandle{}
                                       : place == Place::Root ? tree.root
                                       : place == Place::Leaf ? tree.a
                                                              : tree.b;
            const ObjectHandle task = tree.Quiet(state, "T");
            REQUIRE(!task.IsNull());
            tree.Get<ProbeTask>(task)->shouldCallTick = !onlyOnEvents;
            tree.Get<ProbeTask>(task)->shouldCallTickOnlyOnEvents = onlyOnEvents;
            DelegateRun run(tree);
            REQUIRE(run.started);
            const bool active = place != Place::Inactive;
            CHECK(run.context.NextScheduledTick() == (active && !onlyOnEvents
                                                          ? Tick::EveryFrame(Reason::TaskTicking)
                                                          : Tick::Sleeping()));
            REQUIRE(Send(tree, run.context, tree.mode, 1));
            CHECK(run.context.NextScheduledTick() == (active ? Tick::EveryFrame(Reason::TaskTicking)
                                                             : Tick::NextFrame(Reason::Event)));
            CHECK(run.Stops());
        }
    }
}

// 활성 상태에 볼 전환이 있는지다. OnEvent와 OnDelegate는 그 일이 있을 때만이다.
TEST(StateTreeSchedule_NextTransitions) {
    {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        const ObjectHandle transition = tree.Goto(tree.root, Trigger::OnTick, tree.b);
        REQUIRE(!tree.TransitionCondition(transition, "No", false).IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick() == Tick::EveryFrame(Reason::TransitionTicking));
        CHECK(run.Stops());
    }

    {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        REQUIRE(!OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode)).IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick().IsSleep());
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        CHECK(run.context.NextScheduledTick() == Tick::EveryFrame(Reason::TransitionTicking));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.Stops());
    }

    for (const bool rate : {false, true}) {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        REQUIRE(tree.HearCompletion(tree.OnDelegate(tree.a, tree.b),
                                    IdOf<ProbeTask>(tree, tree.rootTask),
                                    StateTreeTaskCompletionCondition::Completes));
        tree.Get<ProbeTask>(tree.rootTask)->finishIn = state_tree_fixture::ProbeStopPoint::None;
        tree.Get<StateTreeState>(tree.root)->tasksCompletion = StateTreeTaskCompletionType::All;
        REQUIRE(!tree.Quiet(tree.root, "RT2").IsNull());
        if (rate) {
            tree.Rate(tree.a, 2.0f);
        }

        const StateTreeRuntimeTask* finishing = nullptr;
        tree.Get<ProbeTask>(tree.rootTask)->publishSelf = &finishing;
        StateTreeWeakExecutionContext weak;
        CallbackOf catching([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                                TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                weak = context.MakeWeakExecutionContext();
            }
        });
        tree.Get<ProbeTask>(tree.rootTask)->callback = &catching;
        DelegateRun run(tree);
        REQUIRE(run.started && finishing != nullptr);
        CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
        CHECK(run.context.NextScheduledTick() ==
              (rate ? Tick::NextFrame(Reason::Delegate)
                    : Tick::EveryFrame(Reason::TransitionTicking)));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.Stops());
    }
}

// 정한 간격은 다른 상태의 Tick 바람보다 앞서고 가장 짧은 것을 쓴다. 0은 frame마다다.
TEST(StateTreeSchedule_NextCustomRate) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    tree.Get<ProbeTask>(tree.aTask)->shouldCallTick = true;
    tree.Rate(tree.root, 2.0f);
    {
        DelegateRun run(tree);
        REQUIRE(run.started);
        const Tick slow = Tick::After(2.0f, Reason::StateCustomTickRate);
        CHECK(run.context.NextScheduledTick() == slow);
        auto added = run.context.AddScheduledTickRequest(Tick::After(3.0f));
        REQUIRE(added);
        CHECK(run.context.NextScheduledTick() == slow);
        const Tick sooner = Tick::After(1.0f, Reason::ScheduledTickRequest);
        CHECK(run.context.UpdateScheduledTickRequest(added.Value(), sooner));
        CHECK(run.context.NextScheduledTick() == sooner);
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::Event));
        CHECK(run.Stops());
    }

    tree.Rate(tree.a, 0.5f);
    {
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick() == Tick::After(0.5f, Reason::StateCustomTickRate));
        CHECK(run.Stops());
    }

    tree.Rate(tree.a, 0.0f);
    DelegateRun run(tree);
    REQUIRE(run.started);
    CHECK(run.context.NextScheduledTick() == Tick::EveryFrame(Reason::StateCustomTickRate));
    run.context.RequestTransition(StateIn(run, "B"));
    CHECK(run.Ticks("Root.B"));
    CHECK(run.context.NextScheduledTick() == Tick::After(2.0f, Reason::StateCustomTickRate));
    CHECK(run.Stops());
}

// 판정을 기다리는 일이다: 전환 요청, event, 끝난 상태, 켜진 task가 없는 상태.
TEST(StateTreeSchedule_NextPending) {
    {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        DelegateRun run(tree);
        REQUIRE(run.started);
        REQUIRE(Send(tree, run.context, tree.mode, 1));
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::Event));
        run.context.RequestTransition(StateIn(run, "B"));
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::TransitionRequest));
        auto added = run.context.AddScheduledTickRequest(Tick::NextFrame());
        REQUIRE(added);
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::ScheduledTickRequest));
        CHECK(run.context.RemoveScheduledTickRequest(added.Value()));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.Stops());
    }

    {
        ScheduleTree tree;
        REQUIRE(tree.ready);
        tree.Get<ProbeTask>(tree.aTask)->enterResult = Status::Succeeded;
        REQUIRE(!tree.Goto(tree.a, Trigger::OnStateCompleted, tree.b).IsNull());
        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::CompletedState));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.Stops());
    }

    // task가 하나도 없는 경로는 Tick이 끝낸다. 정한 간격이 있으면 그 간격에 끝낸다.
    for (const bool rate : {false, true}) {
        DelegateScene tree;
        REQUIRE(tree.Ready());
        tree.scene.Schema(tree.tree)->allowScheduledTick = true;
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle a = tree.Child(root, "A");
        const ObjectHandle b = tree.Child(root, "B");
        const ObjectHandle task = tree.Task(b, "BT");
        REQUIRE(!task.IsNull() && !tree.Goto(a, Trigger::OnStateCompleted, b).IsNull());
        tree.Get<ProbeTask>(task)->shouldCallTick = false;
        if (rate) {
            tree.Get<StateTreeState>(a)->hasCustomTickRate = true;
            tree.Get<StateTreeState>(a)->customTickRate = 2.0f;
        }

        DelegateRun run(tree);
        REQUIRE(run.started);
        CHECK(run.context.NextScheduledTick() ==
              (rate ? Tick::After(2.0f, Reason::StateCustomTickRate)
                    : Tick::NextFrame(Reason::CompletedState)));
        CHECK(run.Ticks("Root.B"));
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.Stops());
    }
}

// 지연 전환의 남은 시간과 노드의 시간 요청 가운데 짧은 것이다.
TEST(StateTreeSchedule_NextDelay) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    const ObjectHandle transition = OnEvent(tree, tree.a, tree.b, EventDesc(tree.mode));
    REQUIRE(!transition.IsNull());
    tree.Get<StateTreeTransition>(transition)->delayTransition = true;
    tree.Get<StateTreeTransition>(transition)->delayDuration = 1.0f;
    DelegateRun run(tree);
    REQUIRE(run.started);
    REQUIRE(Send(tree, run.context, tree.mode, 1));
    CHECK(run.Ticks("Root.A"));
    CHECK(run.context.NextScheduledTick() == Tick::After(1.0f, Reason::DelayedTransition));
    CHECK(run.Ticks("Root.A"));
    CHECK(run.context.NextScheduledTick() == Tick::After(1.0f - Step, Reason::DelayedTransition));
    const Tick sooner = Tick::After(0.5f, Reason::ScheduledTickRequest);
    REQUIRE(run.context.AddScheduledTickRequest(sooner));
    CHECK(run.context.NextScheduledTick() == sooner);
    // 자는 동안의 시간을 한 번에 넘긴다.
    CHECK(run.context.Tick(1.0f) == Status::Running && run.ActiveIs("Root.B"));
    CHECK(run.Stops());
}

// 요청 여럿은 EveryFrame, NextFrame, 가장 짧은 시간 순으로 하나를 고른다.
TEST(StateTreeSchedule_RequestOrder) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    StateTreeExecutionContext& context = run.context;
    const Tick shorter = Tick::After(1.0f, Reason::Event);
    auto slow = context.AddScheduledTickRequest(Tick::After(2.0f));
    auto fast = context.AddScheduledTickRequest(shorter);
    auto sleeping = context.AddScheduledTickRequest(Tick::Sleeping());
    REQUIRE(slow && fast && sleeping);
    CHECK(slow.Value().IsValid() && slow.Value() != fast.Value());
    CHECK(context.NextScheduledTick() == shorter);
    // 까닭 없는 요청은 요청이 까닭이다.
    CHECK(context.UpdateScheduledTickRequest(sleeping.Value(), Tick::NextFrame()));
    CHECK(context.NextScheduledTick() == Tick::NextFrame(Reason::ScheduledTickRequest));
    CHECK(context.UpdateScheduledTickRequest(slow.Value(), Tick::EveryFrame()));
    CHECK(context.NextScheduledTick() == Tick::EveryFrame(Reason::ScheduledTickRequest));
    CHECK(context.RemoveScheduledTickRequest(slow.Value()));
    CHECK(context.RemoveScheduledTickRequest(sleeping.Value()));
    CHECK(context.NextScheduledTick() == shorter);
    CHECK(!context.RemoveScheduledTickRequest(slow.Value()));
    CHECK(!context.UpdateScheduledTickRequest(slow.Value(), Tick::EveryFrame()));
    CHECK(!context.RemoveScheduledTickRequest(StateTreeScheduledTickHandle{}));

    // 새 실행은 요청 없이 시작하고 앞 실행의 handle은 새 요청을 가리키지 않는다.
    REQUIRE(context.Start() == Status::Running);
    CHECK(context.NextScheduledTick().IsSleep());
    auto next = context.AddScheduledTickRequest(shorter);
    REQUIRE(next);
    CHECK(!context.RemoveScheduledTickRequest(fast.Value()));
    CHECK(context.NextScheduledTick() == shorter);
    CHECK(run.Stops());
    CHECK(!context.UpdateScheduledTickRequest(next.Value(), shorter));
    const auto stopped = context.AddScheduledTickRequest(shorter);
    CHECK(!stopped && stopped.Error() == ErrorCode::NotReady);
}

TEST(StateTreeSchedule_RequestAllocationFailure) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        ExecRun run(templ, allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        allocator.FailFrom(1);
        const auto added = run.context.AddScheduledTickRequest(Tick::EveryFrame());
        allocator.FailFrom(0);
        CHECK(!added && added.Error() == ErrorCode::OutOfMemory);
        CHECK(run.context.NextScheduledTick().IsSleep());
        CHECK(run.context.Stop() == Status::Stopped);
    }

    CHECK(allocator.live == 0);
}

// 갱신 밖에서 생긴 일마다 까닭 하나로 깨운다.
TEST(StateTreeSchedule_WakeReasons) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    StateTreeWeakExecutionContext weak;
    CallbackOf catching([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                            TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    });
    tree.Get<ProbeTask>(tree.aTask)->callback = &catching;
    REQUIRE(!tree.Goto(tree.a, Trigger::OnStateCompleted, tree.b).IsNull());
    DelegateRun run(tree);
    REQUIRE(run.started);
    StateTreeExecutionContext& context = run.context;
    Wakes wakes;
    run.data.SetTickScheduler(&wakes);
    CHECK(Send(tree, context, tree.mode, 1));
    CHECK(wakes.Took(Reason::Event));
    context.RequestTransition(StateIn(run, "A"));
    CHECK(wakes.Took(Reason::TransitionRequest));
    CHECK(run.Ticks("Root.A"));
    CHECK(wakes.count == 0);

    auto added = context.AddScheduledTickRequest(Tick::After(2.0f));
    REQUIRE(added);
    CHECK(wakes.Took(Reason::ScheduledTickRequest));
    // 고른 값이 바뀌지 않으면 깨우지 않는다.
    auto later = context.AddScheduledTickRequest(Tick::After(3.0f));
    REQUIRE(later);
    CHECK(wakes.count == 0);
    CHECK(weak.UpdateScheduledTickRequest(added.Value(), Tick::After(1.0f)));
    CHECK(wakes.Took(Reason::ScheduledTickRequest));
    CHECK(!weak.UpdateScheduledTickRequest(StateTreeScheduledTickHandle{}, Tick::NextFrame()));
    CHECK(context.RemoveScheduledTickRequest(added.Value()));
    CHECK(wakes.Took(Reason::ScheduledTickRequest));

    CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(wakes.Took(Reason::CompletedState));
    CHECK(run.Ticks("Root.B"));
    CHECK(wakes.count == 0);
    CHECK(context.MakeWeakExecutionContext().Run(
        [](StateTreeExecutionContext& now) noexcept { static_cast<void>(now.Stop()); }));
    CHECK(wakes.Took(Reason::StopRequest));
    CHECK(context.Tick(Step) == Status::Stopped);
    CHECK(wakes.count == 0);

    // 돌고 있지 않은 tree는 깨우지 않는다.
    CHECK(Send(tree, context, tree.mode, 1));
    CHECK(wakes.count == 0);
    REQUIRE(context.Start() == Status::Running);
    CHECK(wakes.count == 0);
    run.data.SetTickScheduler(nullptr);
    CHECK(Send(tree, context, tree.mode, 1));
    CHECK(wakes.count == 0);
    CHECK(run.Stops());
}

// 들어가기·나가기 콜백이 남는 부모 task를 끝내면 다음 frame에 돌아 그 완료를 처리한다.
TEST(StateTreeSchedule_NextFinishedInside) {
    enum class Moment : uint8 {
        Start,
        Exit,
        Enter
    };

    for (const Moment moment : {Moment::Start, Moment::Exit, Moment::Enter}) {
        for (const bool global : {false, true}) {
            ScheduleTree tree;
            REQUIRE(tree.ready);
            StateTreeWeakExecutionContext outer;
            bool done = false;
            CallbackOf catching([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                                    TestCall call) noexcept {
                if (call == TestCall::EnterState) {
                    outer = context.MakeWeakExecutionContext();
                }
            });
            const auto finish = [&](TestCall call, TestCall when) noexcept {
                if (call == when && !done) {
                    done = true;
                    CHECK(outer.FinishTask(StateTreeFinishTaskType::Succeeded));
                }
            };
            CallbackOf onA([&](StateTreeExecutionContext&, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
                if (moment != Moment::Enter) {
                    finish(call,
                           moment == Moment::Start ? TestCall::EnterState : TestCall::ExitState);
                }
            });
            CallbackOf onB([&](StateTreeExecutionContext&, const StateTreeRuntimeNode&,
                               TestCall call) noexcept {
                if (moment == Moment::Enter) {
                    finish(call, TestCall::EnterState);
                }
            });
            const ObjectHandle finished = global ? tree.Quiet(ObjectHandle{}, "GT") : tree.rootTask;
            REQUIRE(!finished.IsNull());
            tree.Get<ProbeTask>(finished)->callback = &catching;
            tree.Get<ProbeTask>(tree.aTask)->callback = &onA;
            tree.Get<ProbeTask>(tree.bTask)->callback = &onB;
            DelegateRun run(tree);
            REQUIRE(run.started);
            if (moment != Moment::Start) {
                CHECK(run.context.NextScheduledTick().IsSleep());
                run.context.RequestTransition(StateIn(run, "B"));
                CHECK(run.Ticks("Root.B"));
            }

            CHECK(done);
            CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::CompletedState));
            // 전역의 완료는 tree를 끝내고, 뿌리의 완료는 전환이 없으므로 뿌리를 다시 고른다.
            if (global) {
                CHECK(run.context.Tick(Step) == Status::Succeeded);
            } else {
                CHECK(run.Ticks("Root.A"));
                CHECK(run.context.NextScheduledTick().IsSleep());
                CHECK(run.Stops());
            }
        }
    }
}

// Run 안에서 다른 온전한 문맥으로 멈춰도 미루고 깨운다.
TEST(StateTreeSchedule_WakeStopInRun) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    DelegateRun run(tree);
    REQUIRE(run.started);
    Wakes wakes;
    run.data.SetTickScheduler(&wakes);
    const StateTreeWeakExecutionContext weak = run.context.MakeWeakExecutionContext();
    const auto stop = [&](Status expected) noexcept {
        CHECK(weak.Run([&](StateTreeExecutionContext&) noexcept {
            StateTreeExecutionContext full(run.data, &tree.names.dictionary);
            CHECK(full.Stop(Status::Succeeded) == expected);
        }));
    };
    stop(Status::Running);
    CHECK(wakes.Took(Reason::StopRequest));
    CHECK(run.context.NextScheduledTick() == Tick::NextFrame(Reason::StopRequest));
    CHECK(run.context.Tick(Step) == Status::Succeeded);
    // 돌고 있지 않으면 미룰 것이 없다.
    stop(Status::Unset);
    CHECK(wakes.count == 0);
}

// 갱신 밖의 복사가 할당에 실패하면 깨워서 다음 Tick이 Failed로 끝낸다.
TEST(StateTreeSchedule_WakeCopyFailure) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    BindingValues values(tree.scene.env.allocator);
    StateTreeWeakExecutionContext weak;
    CallbackOf catching([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                            TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    });
    const Guid source = AddRefTask(tree, tree.root, "S", values);
    const Guid target = AddRefTask(tree, tree.a, "D", values, &catching);
    const StateTreeBindingSegment counts[] = {FieldSegment<BindingValues>(tree, "counts")};
    REQUIRE(source != Guid{} && target != Guid{});
    REQUIRE(BindPath(tree, source, Segments(counts), target, Segments(counts)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    state_tree_test::TreeLiveAllocator allocator(tree.scene.env.allocator);
    {
        ExecRun run(templ, allocator, &tree.names.dictionary);
        REQUIRE(run.ready && run.context.Start() == Status::Running);
        Wakes wakes;
        run.data.SetTickScheduler(&wakes);
        REQUIRE(InstanceOf<BindingValues>(run, source)->counts.TryPushBack(1));
        CHECK(weak.Run([&](StateTreeExecutionContext& context) noexcept {
            allocator.FailFrom(1);
            CHECK(!context.CopyInputBindings());
            allocator.FailFrom(0);
        }));
        CHECK(wakes.Took(Reason::StopRequest));
        CHECK(run.context.Tick(Step) == Status::Failed);
        weak = StateTreeWeakExecutionContext{};
    }

    CHECK(allocator.live == 0);
}

// 끝남을 듣는 콜백과 전환이 함께 있으면 완료, 알림 순으로 깨운다.
TEST(StateTreeSchedule_WakeFinishHeard) {
    DelegateScene tree;
    REQUIRE(tree.Ready());
    tree.scene.Schema(tree.tree)->allowScheduledTick = true;
    StateTreeWeakExecutionContext weak;
    CallbackOf catching([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&,
                            TestCall call) noexcept {
        if (call == TestCall::EnterState) {
            weak = context.MakeWeakExecutionContext();
        }
    });
    const ObjectHandle root = tree.Root("Root");
    const ObjectHandle a = tree.Child(root, "A");
    const ObjectHandle b = tree.Child(root, "B");
    const Guid task = tree.Add(a, "T", &catching);
    REQUIRE(!b.IsNull() && task != Guid{});
    REQUIRE(tree.HearCompletion(tree.OnDelegate(a, b), task,
                                StateTreeTaskCompletionCondition::Succeeds));
    DelegateRun run(tree);
    REQUIRE(run.started);
    Wakes wakes;
    run.data.SetTickScheduler(&wakes);
    CHECK(weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(wakes.count == 2);
    CHECK(wakes.reasons[0] == Reason::CompletedState && wakes.reasons[1] == Reason::Delegate);
    CHECK(run.Ticks("Root.B"));
    CHECK(run.Stops());
}

// 활성 전환이 듣는 알림만 깨운다. 갱신 중의 일은 깨우지 않는다.
TEST(StateTreeSchedule_WakeDelegate) {
    for (const bool heard : {true, false}) {
        DelegateScene tree;
        REQUIRE(tree.Ready());
        tree.scene.Schema(tree.tree)->allowScheduledTick = true;
        StateTreeWeakExecutionContext weak;
        bool act = false;
        CallbackOf acting([&](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
                              TestCall call) noexcept {
            if (call == TestCall::EnterState) {
                weak = context.MakeWeakExecutionContext();
            } else if (call == TestCall::Tick && act) {
                CHECK(context.SendEvent(TagOf(tree.mode)));
                context.BroadcastDelegate(DelegatesOf(context, node).first);
                CHECK(context.AddScheduledTickRequest(Tick::After(1.0f)));
            }
        });
        const ObjectHandle root = tree.Root("Root");
        const ObjectHandle b = tree.Child(root, "B");
        const Guid task = tree.Add(root, "RT", &acting);
        REQUIRE(!b.IsNull() && task != Guid{});
        REQUIRE(!heard || tree.Hear(tree.OnDelegate(root, b), task, "first"));
        DelegateRun run(tree);
        REQUIRE(run.started);
        Wakes wakes;
        run.data.SetTickScheduler(&wakes);
        CHECK(weak.BroadcastDelegate(InstanceOf<DelegateData>(run, task)->first));
        CHECK(heard ? wakes.Took(Reason::Delegate) : wakes.count == 0);
        act = true;
        CHECK(run.Ticks("Root.B"));
        CHECK(wakes.count == 0);
        CHECK(run.Stops());
    }

    // 스키마가 허락하지 않으면 늘 돌고 있으므로 깨우지 않는다.
    ScheduleTree tree;
    REQUIRE(tree.ready);
    tree.scene.Schema(tree.tree)->allowScheduledTick = false;
    DelegateRun run(tree);
    REQUIRE(run.started);
    Wakes wakes;
    run.data.SetTickScheduler(&wakes);
    CHECK(Send(tree, run.context, tree.mode, 1));
    CHECK(wakes.count == 0);
    CHECK(run.Stops());
}

// 상태의 tick 간격은 압축 상태로 옮긴다. 잘못된 값은 Error, 허락하지 않는 스키마는 Warning이다.
TEST(StateTreeCompile_CustomTickRate) {
    ScheduleTree tree;
    REQUIRE(tree.ready);
    tree.Rate(tree.a, 0.25f);
    // 켜지 않은 상태의 값은 보지 않는다.
    tree.Get<StateTreeState>(tree.b)->customTickRate = -1.0f;
    {
        const SharedPtr<const StateTreeTemplate> templ = tree.Build();
        REQUIRE(templ.Get() != nullptr);
        const StateTreeCompactState& a =
            templ->States()[state_tree_exec_test::StateNamed(*templ, "A").index];
        const StateTreeCompactState& b =
            templ->States()[state_tree_exec_test::StateNamed(*templ, "B").index];
        CHECK(a.hasCustomTickRate && a.customTickRate == 0.25f);
        CHECK(!b.hasCustomTickRate && b.customTickRate == 0.0f);
    }

    for (const float seconds : {-0.5f, platform::PlatformMath::Infinity<float>(),
                                platform::PlatformMath::QuietNaN<float>()}) {
        tree.Rate(tree.a, seconds);
        state_tree_test::TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(tree.Build().Get() == nullptr);
        CHECK(logs.Count(LogLevel::Error, BadRateError) == 1);
    }

    tree.Rate(tree.a, 0.25f);
    tree.scene.Schema(tree.tree)->allowScheduledTick = false;
    state_tree_test::TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(logs.Count(LogLevel::Warning, RateNotUsedWarning) == 1);
    CHECK(!templ->States()[state_tree_exec_test::StateNamed(*templ, "A").index].hasCustomTickRate);
}

} // namespace state_tree_schedule_tests_file

} // namespace rocks::test
