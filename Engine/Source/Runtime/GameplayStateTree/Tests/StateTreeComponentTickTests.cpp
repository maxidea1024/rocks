#include "StateTreeComponentTestSupport.h"

#include "../Private/GameplayStateTreeSettings.h"

#include <Base/InitializerList.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Gameplay/Ai/AiRequestPriority.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Tasks/StateTreeDelayTask.generated.h>
#include <StateTree/Tasks/StateTreeDelayTask.h>

// StateTreeComponent의 Tick 예약과 일시정지의 시험이다(Docs/Design/StateTree 12.6절, SR6b).
namespace rocks::test {

namespace state_tree_component_tick_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using rocks::test::config::ConfigFixture;
using Status = StateTreeRunStatus;

constexpr StringView ScheduledTickVariable = "state_tree.component.scheduled_tick_enabled";
constexpr float DelaySeconds = 0.5f;
constexpr uint32 DelayFrames = 30;
// 잔 시간을 한꺼번에 받으면 지연이 바로 끝나는 길이다.
constexpr uint32 LongFrames = 2 * DelayFrames;

// Root{A, B}다. A에서 event를 받으면 B로 간다. 어느 task도 Tick을 바라지 않는다.
struct QuietScene : BrainScene<> {
    QuietScene() noexcept {
        a = tree.Child(tree.root, "A");
        b = tree.Child(tree.root, "B");
        ready = !a.IsNull() && !b.IsNull() && Quiet("AT", a) != nullptr &&
                Quiet("BT", b) != nullptr && OnValue(a, b);
    }

    bool OpenAndStart() noexcept {
        if (!ready || !Open() || !Set()) {
            return false;
        }

        Frames(1);
        return Running();
    }

    uint32 Entered(StringView task) const noexcept {
        return tree.log.Count(task, TestCall::EnterState);
    }

    ObjectHandle a;
    ObjectHandle b;
    bool ready = false;
};

// Root의 Delay task가 끝나면 tree가 끝난다. Other로 가는 event 전환은 없는 event를 본다.
struct DelayScene : BrainScene<> {
    DelayScene() noexcept {
        const ObjectHandle node = tree.scene.Node<StateTreeDelayTask>(tree.tree, "D");
        ready = tree.scene.AddTask(tree.root, node) &&
                !tree.Link(tree.root, StateTreeTransitionTrigger::OnStateSucceeded,
                           StateTreeTransitionType::Succeeded)
                     .IsNull();
        if (ready) {
            tree.Get<StateTreeDelayTask>(node)->instance.duration = DelaySeconds;
        }
    }

    // 끝날 때까지의 frame 수다. limit을 넘으면 0이다.
    uint32 FramesToFinish(uint32 limit) noexcept {
        for (uint32 count = 1; count <= limit; ++count) {
            Frames(1);
            if (!Running()) {
                return count;
            }
        }

        return 0;
    }

    bool ready = false;
};

bool About(uint32 frames, uint32 expected) noexcept {
    return frames + 1 >= expected && frames <= expected + 2;
}

} // namespace

// 할 일이 없으면 자고, event가 오면 다음 frame에 처리하고 다시 잔다.
TEST(StateTreeComponentTick_SleepsUntilAnEvent) {
    QuietScene scene;
    REQUIRE(scene.OpenAndStart());
    CHECK(!scene.Ticking() && scene.Entered("AT") == 1 && scene.Entered("BT") == 0);
    scene.Frames(3);
    CHECK(!scene.Ticking());
    CHECK(scene.Send());
    CHECK(scene.Ticking() && scene.Entered("BT") == 0);
    scene.Frames(1);
    CHECK(scene.Entered("BT") == 1);
    scene.Frames(1);
    CHECK(!scene.Ticking() && scene.Running());

    // AI 메시지도 깨운다.
    uint32 heard = 0;
    auto name = scene.game.engine->Names().TryIntern("Heard");
    REQUIRE(name);
    REQUIRE(scene.On([&](StateTreeComponent& value) noexcept {
        return value
            .RegisterMessageObserver(
                name.Value(), {},
                AiMessageObserver::CreateLambda(
                    [&](BrainComponent&, const AiMessage&) noexcept { ++heard; }))
            .IsOk();
    }));
    scene.Do([&](StateTreeComponent& value) noexcept {
        AiMessage message;
        message.messageName = name.Value();
        value.HandleMessage(message);
    });
    CHECK(heard == 0 && scene.Ticking());
    scene.Frames(2);
    CHECK(heard == 1 && !scene.Ticking());
}

// CVar를 끄면 할 일이 없어도 frame마다 돈다.
TEST(StateTreeComponentTick_ScheduleCanBeTurnedOff) {
    ConfigFixture fixture;
    REQUIRE(RegisterGameplayStateTreeSettings(fixture.Context()));
    REQUIRE(fixture.Context().AddAssignment(rocks::config::ConfigLayer::Session, "test",
                                            ScheduledTickVariable, "false"));
    REQUIRE(fixture.Context().Sync());
    CHECK(!IsStateTreeScheduledTickEnabled());
    QuietScene scene;
    REQUIRE(scene.OpenAndStart());
    scene.Frames(2);
    CHECK(scene.Ticking());
}

// 기다리는 동안 자고, 도중에 event로 깨도 지난 시간을 잃지 않는다.
TEST(StateTreeComponentTick_DelayKeepsTime) {
    for (const bool wakes : {false, true}) {
        DelayScene scene;
        REQUIRE(scene.ready && scene.Open() && scene.Set());
        scene.Frames(1);
        REQUIRE(scene.Running() && scene.Ticking());
        uint32 waited = 0;
        if (wakes) {
            for (uint32 index = 0; index < 3; ++index) {
                scene.Frames(DelayFrames / 5);
                waited += DelayFrames / 5;
                CHECK(scene.Send());
            }
        }

        const uint32 left = scene.FramesToFinish(LongFrames);
        CHECK(left != 0 && About(waited + left, DelayFrames));
        CHECK(scene.Status() == Status::Succeeded);
    }
}

// 일시정지 동안은 돌지 않고 시간도 세지 않는다. 온 event는 이은 뒤 처리한다.
TEST(StateTreeComponentTick_Pause) {
    const auto pause = [](StateTreeComponent& value) noexcept { value.PauseLogic("test"); };
    const auto resume = [](StateTreeComponent& value) noexcept {
        CHECK(value.ResumeLogic("test") == AiLogicResuming::Continue);
    };
    QuietScene quiet;
    REQUIRE(quiet.OpenAndStart());
    quiet.Do(pause);
    CHECK(quiet.Send());
    quiet.Frames(3);
    CHECK(quiet.Running() && !quiet.Ticking() && quiet.Entered("BT") == 0);
    CHECK(quiet.On([](StateTreeComponent& value) noexcept { return value.IsPaused(); }));
    quiet.Do(resume);
    quiet.Frames(1);
    CHECK(quiet.Entered("BT") == 1);

    DelayScene delay;
    REQUIRE(delay.ready && delay.Open() && delay.Set());
    delay.Frames(1);
    delay.Do(pause);
    delay.Frames(LongFrames);
    CHECK(delay.Running() && !delay.Ticking());
    delay.Do(resume);
    const uint32 left = delay.FramesToFinish(LongFrames);
    CHECK(left != 0 && About(left, DelayFrames));

    // 일시정지 앞에 흐른 시간은 남는다. 되풀이해도 늦어지지 않는다.
    delay.Start();
    delay.Frames(1);
    uint32 waited = 0;
    for (uint32 index = 0; index < 3; ++index) {
        delay.Frames(DelayFrames / 5);
        waited += DelayFrames / 5;
        delay.Do(pause);
        delay.Frames(DelayFrames);
        delay.Do(resume);
        // 일시정지가 아닌데 이어도 예약이 밀리지 않는다.
        delay.Do(resume);
    }

    const uint32 rest = delay.FramesToFinish(LongFrames);
    CHECK(rest != 0 && About(waited + rest, DelayFrames));

    // 일시정지한 채 시작하면 이은 뒤부터 돈다.
    delay.Do(pause);
    delay.Start();
    CHECK(delay.Running() && !delay.Ticking());
    delay.Do(resume);
    CHECK(delay.Ticking());
}

// 꺼 둔 동안의 시간은 세지 않는다. 다음 frame에 돌기로 한 채 꺼도 같다.
TEST(StateTreeComponentTick_DisabledTimeIsNotCounted) {
    for (const bool wholeActor : {false, true}) {
        DelayScene scene;
        REQUIRE(scene.ready && scene.Open() && scene.Set());
        scene.Frames(1);
        REQUIRE(scene.Running());
        World& world = scene.game.Current();
        const auto enable = [&](bool enabled) noexcept {
            const auto set = [&](auto& value) noexcept { return value.SetEnabled(enabled).IsOk(); };
            const auto done = wholeActor ? world.With<Actor>(scene.actor, set)
                                         : world.With<StateTreeComponent>(scene.brain, set);
            return done && done.Value();
        };
        CHECK(scene.Send());
        REQUIRE(enable(false));
        scene.Frames(LongFrames);
        REQUIRE(scene.Running() && enable(true));
        const uint32 left = scene.FramesToFinish(LongFrames);
        CHECK(left != 0 && About(left, DelayFrames));
    }
}

// 자원 잠금이 풀릴 때 다시 시작하게 하면, 처음부터 돌고 Tick도 켜진다.
TEST(StateTreeComponentTick_RestartOnUnlock) {
    BrainScene<> scene;
    REQUIRE(!scene.tree.Task(scene.tree.root, "T").IsNull());
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(1);
    scene.Do([](StateTreeComponent& value) noexcept {
        value.LockResource(AiRequestPriority::HardScript);
        CHECK(value.IsPaused() && !value.IsTickEnabled());
        value.RequestLogicRestartOnUnlock();
        value.ClearResourceLock(AiRequestPriority::HardScript);
        CHECK(!value.IsPaused() && value.IsRunning() && value.IsTickEnabled());
    });
    CHECK(scene.tree.log.Count("T", TestCall::EnterState) == 2);
    const uint32 ticked = scene.tree.log.Count("T", TestCall::Tick);
    scene.Frames(2);
    CHECK(scene.tree.log.Count("T", TestCall::Tick) == ticked + 2);
}

// 약한 실행 문맥이 일하는 동안 멈추면 다음 frame에 멈춘다. 자거나 일시정지했어도 같다.
TEST(StateTreeComponentTick_StopFromAWeakContext) {
    for (const bool paused : {false, true}) {
        BrainScene<> scene;
        ProbeTask* const task = scene.Quiet("T");
        REQUIRE(task != nullptr);
        StateTreeWeakExecutionContext weak;
        ActionAt action(TestCall::EnterState, [&](StateTreeExecutionContext& context) noexcept {
            weak = context.MakeWeakExecutionContext();
        });
        task->callback = &action;
        REQUIRE(scene.Open() && scene.Set());
        scene.Frames(1);
        REQUIRE(weak.IsValid());
        if (paused) {
            scene.Do([](StateTreeComponent& value) noexcept { value.PauseLogic("test"); });
        }

        CHECK(!scene.Ticking() && scene.statuses.Took(Status::Running));
        CHECK(weak.Run([&](StateTreeExecutionContext&) noexcept { scene.Stop(); }));
        CHECK(!scene.Running() && scene.Status() == Status::Running && scene.Ticking());
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 0);
        scene.Frames(1);
        CHECK(scene.Status() == Status::Unset && !scene.Ticking() && !weak.IsValid());
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
        CHECK(scene.statuses.Took(Status::Stopped));
    }
}

// 컴포넌트가 사라지면 약한 실행 문맥은 무효다.
TEST(StateTreeComponentTick_WeakContextOutlives) {
    BrainScene<> scene;
    ProbeTask* const task = scene.Quiet("T");
    REQUIRE(task != nullptr);
    StateTreeWeakExecutionContext weak;
    ActionAt action(TestCall::EnterState, [&](StateTreeExecutionContext& context) noexcept {
        weak = context.MakeWeakExecutionContext();
    });
    task->callback = &action;
    REQUIRE(scene.Open() && scene.Set());
    scene.Frames(1);
    REQUIRE(weak.IsValid());
    REQUIRE(scene.game.Current().DestroyComponent(scene.brain));
    scene.Frames(1);
    CHECK(!weak.IsValid() && !weak.FinishTask(StateTreeFinishTaskType::Succeeded));
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
}

} // namespace state_tree_component_tick_tests_file

} // namespace rocks::test
