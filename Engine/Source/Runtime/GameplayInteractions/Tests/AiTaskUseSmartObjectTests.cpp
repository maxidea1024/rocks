#include "InteractionAgentTestSupport.h"

#include <Base/InitializerList.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.h>

// 자리로 가서 쓰는 AI task의 시험이다(Docs/Design/SmartObject 6.3절).
namespace rocks::test {

namespace ai_task_use_smart_object_tests_file {

namespace {

using namespace interaction_test;
using Abort = InteractionAbortReason;
using Slots = SmartObjectSlotState;
using Status = StateTreeRunStatus;
using Target = SmartObjectMoveTarget;

constexpr const char* TwiceError = "{Task} can only be set up once, before it is started";
constexpr const char* NoClaimError = "{Task} is started without a claimed slot";
constexpr const char* NoWayWarning = "{Task} can't find a way to its slot: {Error}";
constexpr const char* UnusableWarning = "{Task} can't use its slot: {Error}";
// 멈춘 AI를 지켜보는 frame이다.
constexpr int PausedFrames = 10;
constexpr double StillDistance = 1.0;

// T에 들어간 수다.
uint32 Entered(const InteractionScene& scene) noexcept {
    return scene.tree.log.Count("T", TestCall::EnterState);
}

uint32 Exited(const InteractionScene& scene) noexcept {
    return scene.tree.log.Count("T", TestCall::ExitState);
}

bool RunsTheTree(AgentScene& scene) noexcept {
    return scene.world.RunUntil([&]() noexcept { return Entered(scene) != 0; }, MoveFrameLimit);
}

bool Ends(AgentScene& scene, UseTask& use) noexcept {
    return scene.world.RunUntil([&]() noexcept { return use.Ended(); }, UseTask::EndFrames);
}

// 쓰기를 멈추는 방법이다.
enum class Interrupt : uint8 {
    RequestAbort,
    ExternalCancel,
    DestroyObject,
    DestroyLevel,
    HigherClaim,
    UnPossess,
    DestroyPawn
};

struct InterruptCase {
    Interrupt how;
    // 걸어가는 동안인지, tree를 돌리는 동안인지다.
    bool moving;
    Abort reason;
};

constexpr InterruptCase InterruptCases[] = {
    {Interrupt::RequestAbort, true, Abort::External},
    {Interrupt::RequestAbort, false, Abort::External},
    {Interrupt::ExternalCancel, true, Abort::External},
    {Interrupt::ExternalCancel, false, Abort::External},
    {Interrupt::DestroyObject, true, Abort::SlotInvalidated},
    {Interrupt::DestroyObject, false, Abort::SlotInvalidated},
    {Interrupt::DestroyLevel, true, Abort::SlotInvalidated},
    {Interrupt::DestroyLevel, false, Abort::SlotInvalidated},
    // 점유한 자리는 빼앗지 못한다.
    {Interrupt::HigherClaim, true, Abort::SlotInvalidated},
    {Interrupt::UnPossess, true, Abort::External},
    {Interrupt::UnPossess, false, Abort::External},
    {Interrupt::DestroyPawn, true, Abort::External},
    {Interrupt::DestroyPawn, false, Abort::External},
};

// 다른 task의 주장에 밀려 멈출 수 있는 task로 첫 자리를 쓰기 시작한다.
bool StartPausable(AgentScene& scene, UseTask& use) noexcept {
    UseSmartObjectSetup setup;
    setup.claim = scene.Claim(scene.Slot());
    setup.lockAiLogic = false;
    // Logic 자원이 필요한 우선순위다.
    auto made = AiTask::NewAiTask<AiTaskUseSmartObject>(scene.world.Current(), scene.agent.ai,
                                                        ObjectHandle{},
                                                        AiTaskPriority::AutonomousAi, Name());
    if (!made || !made.Value()->SetUp(setup) || !use.Watch(Move(made.Value()))) {
        return false;
    }

    use.slot = setup.claim.slot;
    use.task->ReadyForActivation();
    return true;
}

bool UnPossess(AgentScene& scene) noexcept {
    return scene.world.Current()
        .With<Controller>(scene.agent.ai, [](Controller& value) noexcept { value.UnPossess(); })
        .IsOk();
}

} // namespace

// 입구까지 걸어가서 tree를 돌리고, 끝나면 자리를 비운 뒤 알린다.
TEST(AiTaskUseSmartObject_WalksToTheEntranceAndRunsTheTree) {
    for (const bool succeeds : {true, false}) {
        AgentScene scene;
        REQUIRE(scene.OpenWithAgent());
        UseTask use(scene);
        SmartObjectEntranceHandle entered;
        ObjectHandle controller;
        scene.hook.Once(TestCall::EnterState, [&](StateTreeExecutionContext& context,
                                                  const StateTreeRuntimeNode&) noexcept {
            using Schema = InteractionStateTreeSchema;
            entered = *static_cast<const SmartObjectEntranceHandle*>(
                context.ContextDataByName(Schema::EntranceHandleName).Memory());
            controller = context.ContextDataByName(Schema::AiControllerName).Handle();
        });
        REQUIRE(use.Start(scene.Slot(), Target::Entrance) && scene.world.Frames(MoveStartFrames));
        CHECK(use.task->IsActive() && Entered(scene) == 0);
        CHECK(scene.StateOf(scene.Slot()) == Slots::Claimed);

        REQUIRE(RunsTheTree(scene));
        CHECK(scene.IsAgentAt(EntrancePlace) && scene.StateOf(scene.Slot()) == Slots::Occupied);
        CHECK(entered.slot == scene.Slot() && entered.entrance == 0);
        CHECK(controller == scene.agent.ai && use.notes == 0);

        scene.hook.FinishWith(succeeds ? StateTreeFinishTaskType::Succeeded
                                       : StateTreeFinishTaskType::Failed);
        REQUIRE(Ends(scene, use));
        CHECK(use.Notes(succeeds ? "SD" : "FD") && use.succeededAtEnd == succeeds);
        CHECK(use.stateAtEnd == Slots::Free && use.task->IsFinished());
        CHECK(use.task->AbortReason() == Abort::None && Exited(scene) == 1);
    }
}

TEST(AiTaskUseSmartObject_OtherMoveTargets) {
    for (const Target target : {Target::None, Target::Slot}) {
        AgentScene scene;
        REQUIRE(scene.OpenWithAgent());
        UseTask use(scene);
        REQUIRE(use.Start(scene.Slot(), target) && RunsTheTree(scene));
        CHECK(scene.IsAgentAt(target == Target::None ? AgentStart : SlotPlace));
        scene.hook.FinishWith(StateTreeFinishTaskType::Succeeded);
        CHECK(Ends(scene, use) && use.Notes("SD"));
    }
}

// 입구가 없으면 자리로 간다. 자리를 대신 쓰지 않게 하면 가지 못한다.
TEST(AiTaskUseSmartObject_WithoutAnEntrance) {
    for (const bool fallback : {true, false}) {
        AgentScene scene;
        REQUIRE(scene.ready);
        static_cast<void>(scene.AddSeat(false));
        REQUIRE(scene.OpenWithAgent());
        UseTask use(scene);
        UseSmartObjectSetup setup;
        setup.claim = scene.Claim(scene.Slot());
        setup.entrance.useSlotLocationAsFallback = fallback;
        TreeLogs logs(LogLevel::Warning);
        LogInstallScope installed(logs.logs);
        REQUIRE(use.Start(setup));
        if (fallback) {
            CHECK(RunsTheTree(scene) && scene.IsAgentAt(SlotPlace));
            continue;
        }

        CHECK(use.Notes("MFD") && use.stateAtEnd == Slots::Free && Entered(scene) == 0);
        CHECK(use.task->AbortReason() == Abort::None);
        CHECK(logs.Count(LogLevel::Warning, NoWayWarning) == 1);
    }
}

// 갈 수 없는 자리면 이동이 실패한다.
TEST(AiTaskUseSmartObject_UnreachableSlot) {
    AgentScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.definition.AddSlot(Vec3d(0.0, 0.0, MoveOffNavmeshHeight)));
    REQUIRE(scene.OpenWithAgent());
    UseTask use(scene);
    REQUIRE(use.Start(scene.Slot(), Target::Slot));
    CHECK(scene.world.RunUntil([&]() noexcept { return use.Ended(); }, MoveFrameLimit));
    CHECK(use.Notes("MFD") && use.stateAtEnd == Slots::Free && Entered(scene) == 0);
}

// tree가 없는 행동의 자리는 예약할 수 있지만 쓰지 못한다.
TEST(AiTaskUseSmartObject_SlotWithoutAnInteraction) {
    AgentScene scene;
    REQUIRE(scene.ready);
    scene.definition.AddBehavior<smart_object_fixture::TestOtherBehavior>();
    REQUIRE(scene.OpenWithAgent());
    UseTask use(scene);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(use.Start(scene.Slot(), Target::None));
    CHECK(use.Notes("FD") && use.stateAtEnd == Slots::Free);
    CHECK(logs.Count(LogLevel::Warning, UnusableWarning) == 1);
}

// 언제 어떻게 멈춰도 한 번 끝나고, 나가는 노드가 까닭을 보고, 자리가 빈다.
TEST(AiTaskUseSmartObject_StopsHoweverItIsInterrupted) {
    for (const InterruptCase& each : InterruptCases) {
        AgentScene scene;
        REQUIRE(scene.OpenWithAgent());
        World& world = scene.world.Current();
        // 자리의 객체는 따로 만든 Level에 있다.
        const auto level = world.CreateLevel("Seats");
        SmartObjectHandle object;
        REQUIRE(level);
        const ObjectHandle seat = scene.Seat(Vec3d{}, object, level.Value());
        REQUIRE(!seat.IsNull());
        UseTask use(scene);
        REQUIRE(use.Start(SlotAt(object, 0), Target::Entrance));
        REQUIRE(each.moving ? scene.world.Frames(MoveStartFrames) : RunsTheTree(scene));
        CHECK(use.notes == 0 && Entered(scene) == (each.moving ? 0u : 1u));

        Abort seen = Abort::None;
        scene.hook.Once(TestCall::ExitState, [&seen](StateTreeExecutionContext& context,
                                                     const StateTreeRuntimeNode&) noexcept {
            seen = AbortReasonIn(context);
        });
        SmartObjectClaimHandle stolen;
        switch (each.how) {
        case Interrupt::RequestAbort:
            use.task->RequestAbort();
            CHECK(use.Ended());
            break;
        case Interrupt::ExternalCancel:
            use.task->ExternalCancel();
            CHECK(use.Ended());
            break;
        case Interrupt::DestroyObject:
            CHECK(world.DestroyActor(seat));
            break;
        case Interrupt::DestroyLevel:
            CHECK(world.DestroyLevel(level.Value()));
            break;
        case Interrupt::HigherClaim:
            stolen = scene.Claim(use.slot, SmartObjectClaimPriority::High);
            CHECK(stolen.IsSet());
            break;
        case Interrupt::UnPossess:
            CHECK(UnPossess(scene));
            break;
        case Interrupt::DestroyPawn:
            CHECK(world.DestroyActor(scene.agent.pawn));
            break;
        }

        CHECK(Ends(scene, use) && use.Notes("FD"));
        CHECK(use.task->AbortReason() == each.reason && !use.task->WasSuccessful());
        CHECK(Exited(scene) == Entered(scene) && seen == (each.moving ? Abort::None : each.reason));

        // 빼앗은 쪽의 예약은 풀지 않는다.
        const bool taken = each.how == Interrupt::HigherClaim;
        CHECK(use.stateAtEnd == Slots::Free);
        CHECK(scene.StateOf(use.slot) == (taken ? Slots::Claimed : Slots::Free));
        CHECK(scene.Objects().IsClaimValid(stolen) == taken);

        // 걷기도 멈췄고, 다시 알리지 않는다.
        CHECK(scene.world.Frames(MoveStartFrames) && use.notes == 2);
        CHECK(each.how == Interrupt::DestroyPawn ||
              AgentStatus(world, scene.agent) == PathFollowingStatus::Idle);
    }
}

// tree의 콜백 안에서 끝내면 그 갱신이 끝난 뒤에 끝난다.
TEST(AiTaskUseSmartObject_EndsAfterTheUpdateOfTheTree) {
    for (const TestCall call : {TestCall::EnterState, TestCall::Tick}) {
        for (const Interrupt how :
             {Interrupt::RequestAbort, Interrupt::ExternalCancel, Interrupt::DestroyObject}) {
            AgentScene scene;
            REQUIRE(scene.OpenWithAgent());
            UseTask use(scene);
            bool early = false;
            scene.hook.Once(call,
                            [&scene, &use, &early, how](StateTreeExecutionContext&,
                                                        const StateTreeRuntimeNode&) noexcept {
                                if (how == Interrupt::RequestAbort) {
                                    use.task->RequestAbort();
                                } else if (how == Interrupt::ExternalCancel) {
                                    use.task->ExternalCancel();
                                } else {
                                    CHECK(scene.Objects().Destroy(scene.object));
                                }

                                early = use.notes != 0 || Exited(scene) != 0;
                            });
            REQUIRE(use.Start(scene.Slot(), Target::None));
            CHECK(Ends(scene, use) && use.Notes("FD") && !early && !scene.hook.IsPending());
            CHECK(use.task->AbortReason() ==
                  (how == Interrupt::DestroyObject ? Abort::SlotInvalidated : Abort::External));
            CHECK(Entered(scene) == 1 && Exited(scene) == 1 && use.stateAtEnd == Slots::Free);
        }
    }
}

// 시작하면서 끝난 tree의 결과가 task의 결과다.
TEST(AiTaskUseSmartObject_TreeCanEndAtOnce) {
    for (const bool succeeds : {true, false}) {
        AgentScene scene;
        REQUIRE(scene.ready);
        scene.probe->enterResult = succeeds ? Status::Succeeded : Status::Failed;
        REQUIRE(scene.OpenWithAgent());
        UseTask use(scene);
        REQUIRE(use.Start(scene.Slot(), Target::None));
        CHECK(Ends(scene, use) && use.Notes(succeeds ? "SD" : "FD"));
        CHECK(use.stateAtEnd == Slots::Free);
    }
}

// 끝을 알리는 동안 task를 놓아도 된다.
TEST(AiTaskUseSmartObject_ListenerCanDropTheTask) {
    AgentScene scene;
    REQUIRE(scene.OpenWithAgent());
    UseSmartObjectSetup setup;
    setup.claim = scene.Claim(scene.Slot());
    setup.moveTo = Target::None;
    auto made = AiTaskUseSmartObject::UseSmartObject(scene.world.Current(), scene.agent.ai, setup);
    REQUIRE(made);
    SharedPtr<AiTaskUseSmartObject> task = Move(made.Value());
    uint32 ended = 0;
    REQUIRE(task->failed.TryAddLambda([&task]() noexcept { task.Reset(); }));
    REQUIRE(task->finished.TryAddLambda([&ended]() noexcept { ++ended; }));
    task->ReadyForActivation();
    REQUIRE(Entered(scene) == 1);
    task->RequestAbort();
    CHECK(!task && ended == 1 && scene.StateOf(scene.Slot()) == Slots::Free);
}

// 만들지 못했거나 시작하지 않고 버린 task도 예약을 푼다.
TEST(AiTaskUseSmartObject_ReleasesTheClaimWithoutStarting) {
    AgentScene scene;
    REQUIRE(scene.OpenWithAgent());
    World& world = scene.world.Current();
    UseSmartObjectSetup setup;
    setup.claim = scene.Claim(scene.Slot());
    {
        const auto dropped = AiTaskUseSmartObject::UseSmartObject(world, scene.agent.ai, setup);
        REQUIRE(dropped);
        CHECK(scene.StateOf(scene.Slot()) == Slots::Claimed);
    }

    CHECK(scene.StateOf(scene.Slot()) == Slots::Free);

    const auto stale = AiTaskUseSmartObject::UseSmartObject(world, scene.agent.ai, setup);
    CHECK(!stale && stale.Error() == ErrorCode::StaleHandle);

    setup.claim = scene.Claim(scene.Slot());
    REQUIRE(setup.claim.IsSet());
    const auto refused = AiTaskUseSmartObject::UseSmartObject(world, scene.actor, setup);
    CHECK(!refused && refused.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.StateOf(scene.Slot()) == Slots::Free);
}

TEST(AiTaskUseSmartObject_IsSetUpOnce) {
    AgentScene scene;
    REQUIRE(scene.OpenWithAgent());
    World& world = scene.world.Current();
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    UseSmartObjectSetup setup;
    setup.claim = scene.Claim(scene.Slot());
    const auto made = AiTaskUseSmartObject::UseSmartObject(world, scene.agent.ai, setup);
    REQUIRE(made);
    const auto again = made.Value()->SetUp(setup);
    CHECK(!again && again.Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, TwiceError) == 1);
    CHECK(scene.Objects().IsClaimValid(setup.claim));

    // 설정하지 않은 task는 시작하자마자 실패한다.
    UseTask use(scene);
    auto bare = AiTask::NewAiTask<AiTaskUseSmartObject>(world, scene.agent.ai, ObjectHandle{},
                                                        AiTaskPriority::High, Name());
    REQUIRE(bare && use.Watch(Move(bare.Value())));
    use.task->ReadyForActivation();
    CHECK(use.Notes("FD") && logs.Count(LogLevel::Error, NoClaimError) == 1);
}

// 기다리는 동안 자리가 없어진 task는 시작하지 않는다.
TEST(AiTaskUseSmartObject_SlotGoneBeforeTheStart) {
    AgentScene scene;
    REQUIRE(scene.OpenWithAgent());
    UseSmartObjectSetup setup;
    setup.claim = scene.Claim(scene.Slot());
    auto made = AiTaskUseSmartObject::UseSmartObject(scene.world.Current(), scene.agent.ai, setup);
    UseTask use(scene);
    REQUIRE(made && use.Watch(Move(made.Value())) && scene.Objects().Destroy(scene.object));
    use.task->ReadyForActivation();
    CHECK(use.Notes("FD") && use.task->AbortReason() == Abort::SlotInvalidated);
    CHECK(Entered(scene) == 0);
}

// Pawn을 놓으면 판단을 잠근 task만 끝난다(UE).
TEST(AiTaskUseSmartObject_UnPossessKeepsATaskWithoutTheLock) {
    AgentScene scene;
    REQUIRE(scene.OpenWithAgent());
    UseTask use(scene);
    REQUIRE(use.Start(scene.Slot(), Target::None, false) && Entered(scene) == 1);
    CHECK(UnPossess(scene) && scene.world.Frames(MoveStartFrames));
    CHECK(use.notes == 0 && Exited(scene) == 0);
    use.task->RequestAbort();
    CHECK(use.Notes("FD"));
}

// 더 급한 task가 판단을 쥔 동안 걷기도 tree도 멈춘다.
TEST(AiTaskUseSmartObject_PausesAndResumes) {
    for (const bool moving : {true, false}) {
        AgentScene scene;
        REQUIRE(scene.OpenWithAgent());
        World& world = scene.world.Current();
        UseTask use(scene);
        REQUIRE(StartPausable(scene, use));
        REQUIRE(moving ? scene.world.Frames(MoveStartFrames) : RunsTheTree(scene));
        REQUIRE(use.task->IsActive());

        const auto claim = GameplayTaskClaimResource::ClaimResource(
            world, scene.agent.ai, AiResourceLogic, AiTaskPriority::Ultimate, Name());
        REQUIRE(claim);
        claim.Value()->ReadyForActivation();
        REQUIRE(scene.world.Frames(MoveStartFrames) && use.task->IsPaused());
        const Vec3d stopped = AgentFeet(world, scene.agent);
        const uint32 ticks = scene.tree.log.Count("T", TestCall::Tick);
        CHECK(scene.world.Frames(PausedFrames));
        CHECK(MoveDistance2D(AgentFeet(world, scene.agent), stopped) < StillDistance);
        CHECK(scene.tree.log.Count("T", TestCall::Tick) == ticks);
        CHECK(Entered(scene) == (moving ? 0u : 1u) && use.notes == 0);

        claim.Value()->EndTask();
        CHECK(RunsTheTree(scene) && scene.IsAgentAt(EntrancePlace));
        scene.hook.FinishWith(StateTreeFinishTaskType::Succeeded);
        CHECK(Ends(scene, use) && use.Notes("SD"));
    }
}

// 밖에서 걷기만 멈추면 가지 못한 것이다. 멈춘 동안이면 이어서 할 때 안다.
TEST(AiTaskUseSmartObject_MoveStoppedFromOutside) {
    for (const bool paused : {true, false}) {
        AgentScene scene;
        REQUIRE(scene.OpenWithAgent());
        World& world = scene.world.Current();
        UseTask use(scene);
        REQUIRE(StartPausable(scene, use) && scene.world.Frames(MoveStartFrames));
        const auto claim = GameplayTaskClaimResource::ClaimResource(
            world, scene.agent.ai, AiResourceLogic, AiTaskPriority::Ultimate, Name());
        REQUIRE(claim);
        if (paused) {
            claim.Value()->ReadyForActivation();
            REQUIRE(scene.world.Frames(MoveStartFrames) && use.task->IsPaused());
        }

        REQUIRE(world.With<AiController>(
            scene.agent.ai, [](AiController& value) noexcept { value.StopMovement(); }));
        if (paused) {
            CHECK(scene.world.Frames(PausedFrames) && use.notes == 0);
            claim.Value()->EndTask();
        }

        CHECK(Ends(scene, use) && use.Notes("MFD") && use.stateAtEnd == Slots::Free);
        CHECK(use.task->AbortReason() == Abort::None && Entered(scene) == 0);
    }
}

} // namespace ai_task_use_smart_object_tests_file

} // namespace rocks::test
