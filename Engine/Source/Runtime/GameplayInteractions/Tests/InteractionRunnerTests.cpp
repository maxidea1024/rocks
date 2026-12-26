#include "GameplayInteractionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTreeTestFixtures/TestExternalDataTask.generated.h>
#include <StateTreeTestFixtures/TestExternalDataTask.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// 점유한 자리에서 StateTree를 돌리는 InteractionRunner의 시험이다(Docs/Design/SmartObject 6.2절).
namespace rocks::test {

namespace interaction_runner_tests_file {

namespace {

using namespace interaction_test;
using Abort = InteractionAbortReason;
using Schema = InteractionStateTreeSchema;
using Status = StateTreeRunStatus;

constexpr const char* IncompleteError =
    "An interaction needs an occupied slot, a user and a smart object with an owner actor";
constexpr const char* BusyError = "An interaction can't be activated again while it is running";
constexpr const char* ContextError =
    "Actor {User} can't run State Tree ({Asset}): its {Data} is {Found}";
constexpr const char* LostWarning =
    "State Tree ({Asset}) of actor {User} lost data it needs and is stopped";
constexpr const char* DiscardedWarning =
    "State Tree ({Asset}) is stopped without exiting its states because its context data or its "
    "owner is gone";

// 노드가 본 문맥 data다.
struct SeenContext {
    void Look(const StateTreeExecutionContext& context) noexcept {
        actor = context.ContextDataByName(Schema::ActorName).Handle();
        objectActor = context.ContextDataByName(Schema::SmartObjectActorName).Handle();
        controller = context.ContextDataByName(Schema::AiControllerName).Handle();
        const StateTreeDataView claimed = context.ContextDataByName(Schema::ClaimedHandleName);
        const StateTreeDataView entered = context.ContextDataByName(Schema::EntranceHandleName);
        if (claimed.IsValid() && entered.IsValid()) {
            claim = *static_cast<const SmartObjectClaimHandle*>(claimed.Memory());
            entrance = *static_cast<const SmartObjectEntranceHandle*>(entered.Memory());
        }

        reason = AbortReasonIn(context);
        ++looks;
    }

    ObjectHandle actor;
    ObjectHandle objectActor;
    ObjectHandle controller;
    SmartObjectClaimHandle claim;
    SmartObjectEntranceHandle entrance;
    Abort reason = Abort::None;
    uint32 looks = 0;
};

// 다음 call에서 문맥 data를 seen에 적게 한다.
void LookIn(InteractionScene& scene, TestCall call, SeenContext& seen) noexcept {
    scene.hook.Once(call, [&seen](StateTreeExecutionContext& context,
                                  const StateTreeRuntimeNode&) noexcept { seen.Look(context); });
}

} // namespace

TEST(InteractionRunner_RunsTheTreeOfTheSlot) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    CHECK(!user.runner.IsActive() && user.Written().IsNull());
    SeenContext seen;
    LookIn(scene, TestCall::EnterState, seen);
    REQUIRE(user.Start() == Status::Running);
    CHECK(user.runner.IsActive() && !user.runner.IsUpdating());
    CHECK(seen.looks == 1 && seen.actor == user.actor && seen.objectActor == scene.actor);
    CHECK(seen.claim == user.setup.claim && !seen.entrance.IsSet() && seen.controller.IsNull());
    CHECK(seen.reason == Abort::None && user.Written() == user.actor);

    CHECK(user.Tick() == Status::Running);
    CHECK(user.Finish(StateTreeFinishTaskType::Succeeded) == Status::Succeeded);
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
    CHECK(!user.runner.IsActive() && user.Written().IsNull() && user.stopped == 0);

    // 자리는 쓰는 쪽이 비운다.
    CHECK(scene.StateOf(scene.Slot()) == SmartObjectSlotState::Occupied);
    CHECK(user.Tick() == Status::Unset && user.error == ErrorCode::NotReady);
    CHECK(user.Release());
}

TEST(InteractionRunner_FailedTreeFails) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    CHECK(user.Finish(StateTreeFinishTaskType::Failed) == Status::Failed);
    CHECK(!user.runner.IsActive() && user.runner.AbortReason() == Abort::None);
}

TEST(InteractionRunner_SeesTheControllerAndTheEntrance) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    user.actor = scene.world.Spawn<Pawn>();
    const ObjectHandle controller = scene.world.SpawnController(user.actor);
    REQUIRE(!controller.IsNull() && user.Sit(scene.Slot()));
    user.setup.entrance.slot = scene.Slot();
    user.setup.entrance.entrance = 2;
    SeenContext seen;
    LookIn(scene, TestCall::EnterState, seen);
    REQUIRE(user.Start() == Status::Running);
    CHECK(seen.controller == controller && seen.actor == user.actor);
    CHECK(seen.entrance == user.setup.entrance);
    CHECK(user.Stop());
}

TEST(InteractionRunner_RefusesAnIncompleteSetup) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    const InteractionSetup good = user.setup;
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    const auto refuses = [&](ErrorCode expected) noexcept {
        return user.Start() == Status::Unset && user.error == expected && !user.runner.IsActive() &&
               user.Written().IsNull();
    };

    user.setup.occupancy = {};
    CHECK(refuses(ErrorCode::InvalidArgument));
    user.setup = good;
    user.setup.user = {};
    CHECK(refuses(ErrorCode::InvalidArgument));

    // 컴포넌트 없이 만든 객체에는 주인 Actor가 없다.
    const auto loose = scene.Objects().Create(scene.shape, At(Vec3d(500.0, 0.0, 0.0)));
    REQUIRE(loose);
    user.setup = scene.Occupy(scene.Claim(SlotAt(loose.Value(), 0)), user.actor);
    REQUIRE(user.setup.occupancy.behavior != nullptr);
    CHECK(refuses(ErrorCode::InvalidArgument));
    CHECK(logs.Count(LogLevel::Error, IncompleteError) == 3);

    user.setup = good;
    REQUIRE(user.Release());
    CHECK(refuses(ErrorCode::StaleHandle));
    CHECK(scene.tree.log.Size() == 0);
}

TEST(InteractionRunner_NeedsSmartObjects) {
    GameWorld world;
    REQUIRE(world.Start());
    InteractionRunner runner(world.allocator);
    const auto started = runner.Activate(world.Current(), InteractionSetup{}, {});
    CHECK(!started && started.Error() == ErrorCode::NotReady && !runner.IsActive());
}

// 두 Actor의 클래스가 스키마와 맞아야 한다.
TEST(InteractionRunner_ChecksTheActorClasses) {
    for (const bool ofUser : {true, false}) {
        InteractionScene scene;
        REQUIRE(scene.ready);
        Schema& schema = scene.tree.Schema();
        (ofUser ? schema.contextActorClass : schema.smartObjectActorClass) =
            ClassRef<Actor>::Of<Pawn>();
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        CHECK(user.Start() == Status::Unset && user.error == ErrorCode::InvalidArgument);
        CHECK(logs.Count(LogLevel::Error, ContextError) == 1);
        CHECK(!user.runner.IsActive() && user.Written().IsNull() && scene.tree.log.Size() == 0);
    }
}

TEST(InteractionRunner_CantBeActivatedTwice) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(user.Start() == Status::Unset && user.error == ErrorCode::Busy);
    CHECK(logs.Count(LogLevel::Error, BusyError) == 1);

    // 앞의 실행은 그대로 돈다.
    CHECK(user.runner.IsActive() && user.Written() == user.actor);
    CHECK(user.Tick() == Status::Running);
    CHECK(scene.tree.log.Count("T", TestCall::EnterState) == 1);
    CHECK(user.Stop() && user.stopped == 0);
}

// 밖에서 멈추면 그 자리에서 나간다. 나가는 노드는 까닭과 자리를 볼 수 있다.
TEST(InteractionRunner_StopsFromOutside) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    SeenContext seen;
    ObjectHandle written;
    scene.hook.Once(TestCall::ExitState,
                    [&](StateTreeExecutionContext& context, const StateTreeRuntimeNode&) noexcept {
                        seen.Look(context);
                        written = user.Written();
                    });
    CHECK(user.Stop(Abort::SlotInvalidated));
    CHECK(seen.looks == 1 && seen.reason == Abort::SlotInvalidated && seen.actor == user.actor);
    CHECK(written == user.actor && user.Written().IsNull());
    CHECK(scene.tree.log.Find("T", TestCall::ExitState).status == Status::Stopped);
    CHECK(!user.runner.IsActive() && user.stopped == 0);

    // 멈춘 것을 또 멈춰도 된다. 까닭은 바뀌지 않는다.
    CHECK(user.Stop(Abort::External));
    CHECK(user.runner.AbortReason() == Abort::SlotInvalidated);
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);

    // 같은 예약으로 다시 시작하면 처음 상태다.
    LookIn(scene, TestCall::EnterState, seen);
    REQUIRE(user.Start() == Status::Running);
    CHECK(seen.reason == Abort::None && user.runner.AbortReason() == Abort::None);
    CHECK(user.Written() == user.actor && user.Tick() == Status::Running && user.Stop());
}

// 노드의 콜백 안에서는 미뤘다가 그 갱신의 끝에 멈춘다. 처음 준 까닭이 남는다.
TEST(InteractionRunner_StopsAfterTheUpdate) {
    for (const TestCall call :
         {TestCall::EnterState, TestCall::Tick, TestCall::TriggerTransitions}) {
        InteractionScene scene;
        REQUIRE(scene.ready);
        scene.probe->shouldAffectTransitions = true;
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()));
        SeenContext seen;
        bool refused = false;
        scene.hook.Once(
            call, [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&) noexcept {
                refused = !user.Stop(Abort::SlotInvalidated) && !user.Stop(Abort::External) &&
                          user.runner.IsActive() && user.runner.IsUpdating();
                LookIn(scene, TestCall::ExitState, seen);
            });
        const Status started = user.Start();
        CHECK(started == (call == TestCall::EnterState ? Status::Stopped : Status::Running));
        if (started == Status::Running) {
            CHECK(user.Tick() == Status::Stopped);
        }

        CHECK(refused && seen.looks == 1 && seen.reason == Abort::SlotInvalidated);
        CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
        CHECK(!user.runner.IsActive() && user.Written().IsNull() && user.stopped == 0);
    }
}

// 이미 끝나서 나가는 tree의 결과는 바뀌지 않는다.
TEST(InteractionRunner_StopWhileLeavingKeepsTheResult) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    bool refused = false;
    scene.hook.Once(TestCall::Tick, [&](StateTreeExecutionContext& context,
                                        const StateTreeRuntimeNode& node) noexcept {
        context.FinishTask(static_cast<const StateTreeRuntimeTask&>(node),
                           StateTreeFinishTaskType::Succeeded);
        scene.hook.Once(TestCall::ExitState,
                        [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&) noexcept {
                            refused = !user.Stop();
                        });
    });
    CHECK(user.Tick() == Status::Succeeded && refused);
    CHECK(!user.runner.IsActive() && user.Written().IsNull() && user.stopped == 0);
    CHECK(user.runner.AbortReason() == Abort::External);
}

// 노드가 간직한 문맥으로 부른 콜백 안에서 멈추면, 콜백이 끝난 뒤 멈추고 알린다.
TEST(InteractionRunner_ReportsAStopOutsideTheUpdates) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    StateTreeWeakExecutionContext weak;
    scene.hook.Once(TestCall::EnterState, [&weak](StateTreeExecutionContext& context,
                                                  const StateTreeRuntimeNode&) noexcept {
        weak = context.MakeWeakExecutionContext();
    });
    REQUIRE(user.Start() == Status::Running);
    SeenContext seen;
    LookIn(scene, TestCall::ExitState, seen);
    bool refused = false;
    CHECK(weak.Run([&](StateTreeExecutionContext&) noexcept {
        refused = !user.Stop() && user.stopped == 0 && seen.looks == 0;
    }));
    CHECK(refused && user.stopped == 1 && !user.runner.IsActive());
    CHECK(seen.looks == 1 && seen.actor == user.actor && seen.reason == Abort::External);
    CHECK(user.Written().IsNull() && !weak.IsValid());
}

TEST(InteractionRunner_StoppedDelegateCanDestroyIt) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()));
    auto made = UniquePtr<InteractionRunner>::TryMake(scene.world.allocator, scene.world.allocator);
    REQUIRE(made);
    UniquePtr<InteractionRunner> runner = Move(made.Value());
    StateTreeWeakExecutionContext weak;
    scene.hook.Once(TestCall::EnterState, [&weak](StateTreeExecutionContext& context,
                                                  const StateTreeRuntimeNode&) noexcept {
        weak = context.MakeWeakExecutionContext();
    });
    const auto started = runner->Activate(
        scene.world.Current(), user.setup,
        InteractionRunner::StoppedDelegate::CreateLambda([&]() noexcept { runner.Reset(); }));
    REQUIRE(started && started.Value() == Status::Running);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(weak.Run([&](StateTreeExecutionContext&) noexcept {
        static_cast<void>(runner->Deactivate(Abort::External));
    }));
    CHECK(!runner && !weak.IsValid());
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
}

TEST(InteractionRunner_SendsEvents) {
    InteractionScene scene;
    REQUIRE(scene.ready);
    auto* const transition = scene.tree.Get<StateTreeTransition>(scene.tree.Link(
        scene.tree.root, StateTreeTransitionTrigger::OnEvent, StateTreeTransitionType::Succeeded));
    REQUIRE(transition != nullptr);
    transition->requiredEvent.tag = scene.Tag("Event.Go");
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    CHECK(!user.runner.SendEvent(scene.Tag("Event.Go")));
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    CHECK(user.runner.SendEvent(scene.Tag("Event.Break")) && user.Tick() == Status::Running);

    // 노드의 콜백 안에서도 보낼 수 있다.
    bool sent = false;
    scene.hook.Once(TestCall::Tick,
                    [&](StateTreeExecutionContext&, const StateTreeRuntimeNode&) noexcept {
                        sent = user.runner.SendEvent(scene.Tag("Event.Go"));
                    });
    Status status = user.Tick();
    CHECK(sent);
    if (status == Status::Running) {
        status = user.Tick();
    }

    CHECK(status == Status::Succeeded);
    CHECK(!user.runner.SendEvent(scene.Tag("Event.Go")));
}

// 파괴를 기다리는 사용자는 나가는 노드에게만 보인다.
TEST(InteractionRunner_LeavesWithTheDestroyedUser) {
    for (const bool ticked : {true, false}) {
        InteractionScene scene;
        REQUIRE(scene.Open());
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
        SeenContext seen;
        LookIn(scene, TestCall::ExitState, seen);
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        REQUIRE(scene.world.Current().DestroyActor(user.actor));
        if (ticked) {
            CHECK(user.Tick() == Status::Failed);
        } else {
            CHECK(user.Stop());
        }

        CHECK(seen.looks == 1 && seen.actor == user.actor && !user.runner.IsActive());
        CHECK(seen.reason == Abort::External);
        CHECK(logs.Count(LogLevel::Warning, LostWarning) == (ticked ? 1u : 0u));
        CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
    }
}

// 자리의 무효화 알림보다 먼저 돌아도, 객체의 주인이 없어지는 것은 자리가 없어진 것이다.
TEST(InteractionRunner_LeavesWithTheDestroyedObject) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    SeenContext seen;
    LookIn(scene, TestCall::ExitState, seen);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.world.Current().DestroyActor(scene.actor));
    CHECK(user.Tick() == Status::Failed && !user.runner.IsActive());
    CHECK(seen.looks == 1 && seen.objectActor == scene.actor);
    CHECK(seen.reason == Abort::SlotInvalidated);
    CHECK(user.runner.AbortReason() == Abort::SlotInvalidated);
    CHECK(logs.Count(LogLevel::Warning, LostWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 0);
}

// 노드가 바라는 컴포넌트가 도는 동안 없어지면 노드를 부르지 못하고 끝난다.
TEST(InteractionRunner_EndsWithoutTheExternalData) {
    InteractionScene scene;
    REQUIRE(scene.ready);
    scene.tree.Add<state_tree_fixture::TestExternalDataTask>(scene.tree.root, "D").firstType =
        TypeIdOf<BoxComponent>();
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    World& world = scene.world.Current();
    const auto box = world.AddComponent<BoxComponent>(user.actor);
    REQUIRE(box && user.Sit(scene.Slot()) && user.Start() == Status::Running);
    CHECK(user.Tick() == Status::Running);
    REQUIRE(world.DestroyComponent(box.Value()) && scene.world.Frames(1));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(user.Tick() == Status::Failed && !user.runner.IsActive());
    CHECK(user.runner.AbortReason() == Abort::None && user.Written().IsNull());
    CHECK(logs.Count(LogLevel::Warning, LostWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 1);
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 0);
}

// 같은 사용자의 같은 예약은 같은 난수로 시작한다.
TEST(InteractionRunner_RepeatsTheRandomValues) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    const auto draw = [&]() noexcept {
        uint32 drawn = 0;
        scene.hook.Once(TestCall::EnterState, [&drawn](StateTreeExecutionContext& context,
                                                       const StateTreeRuntimeNode&) noexcept {
            drawn = context.Random().NextUInt32();
        });
        CHECK(user.Start() == Status::Running && user.Stop());
        return drawn;
    };
    REQUIRE(user.Sit(scene.Slot()));
    const uint32 first = draw();
    CHECK(draw() == first);

    // 새 예약은 다른 값이다.
    REQUIRE(user.Release() && user.Sit(scene.Slot()));
    CHECK(draw() != first);
}

// 사용자가 이미 없어졌으면 노드를 부르지 못한다.
TEST(InteractionRunner_DiscardsWithoutTheUser) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    REQUIRE(scene.world.Current().DestroyActor(user.actor) && scene.world.Frames(1));
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    CHECK(user.Tick() == Status::Failed && !user.runner.IsActive());
    CHECK(logs.Count(LogLevel::Warning, LostWarning) == 1);
    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 1);
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 0);
}

// 객체가 먼저 없어져도 나가는 노드는 그 주인을 본다.
TEST(InteractionRunner_StopsAfterTheObjectIsGone) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    InteractionUser user(scene);
    REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
    REQUIRE(scene.Objects().Destroy(scene.object));
    CHECK(user.Tick() == Status::Running);
    SeenContext seen;
    LookIn(scene, TestCall::ExitState, seen);
    CHECK(user.Stop());
    CHECK(seen.looks == 1 && seen.objectActor == scene.actor && seen.claim == user.setup.claim);
}

TEST(InteractionRunner_WarnsWhenDestroyedWhileRunning) {
    InteractionScene scene;
    REQUIRE(scene.Open());
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    for (const bool stopped : {true, false}) {
        InteractionUser user(scene);
        REQUIRE(user.Sit(scene.Slot()) && user.Start() == Status::Running);
        CHECK(!stopped || user.Stop());
        CHECK(user.Release());
    }

    CHECK(logs.Count(LogLevel::Warning, DiscardedWarning) == 1);
    CHECK(scene.tree.log.Count("T", TestCall::ExitState) == 1);
}

} // namespace interaction_runner_tests_file

} // namespace rocks::test
