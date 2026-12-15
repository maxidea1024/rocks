#include <Ai/Tests/BtMoveTestSupport.h>

#include <Gameplay/Ai/CrowdAiController.generated.h>
#include <Gameplay/Ai/CrowdAiController.h>
#include <Gameplay/Ai/CrowdFollowingComponent.generated.h>
#include <Gameplay/Ai/CrowdFollowingComponent.h>

// AI4b1 시험이다(Docs/Design/AiRuntime 8.15절): behavior tree가 AI task owner가 되는 표·알림,
// GameplayTaskBase의 기다림·중단, MoveTo·MoveDirectlyToward의 위치·Actor 이동과 실패, key 관찰과
// 중단·멈춤, AI 설정. navmesh는 평평한 바닥이고 물리가 없어 Floating 이동은 받은 속도로 움직인다.
namespace rocks::test::ai_bt_run::bt_move_test::bt_move_node_tests_file {

// 8.12·8.10절: 위치 이동 — task는 brain이 owner·AutonomousAi·"Behavior"·Movement와 Logic
// 필요이고 표 항목 하나, 도착하면 성공해 다음 task로 가고 표·대기열이 빈다. 이미 도착은 바로
// 성공, navmesh 밖 목표는 실패, MoveDirectlyToward는 경로 찾기 없이 간다.
TEST(BtTaskMoveTo_Location) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto toGoal = [&](auto& data) noexcept {
        data.blackboardKey.selectedKeyName = scene.N("Goal");
    };
    auto moveTree = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, toGoal);
    auto directTree = BuildMoveTree<BtTaskMoveDirectlyToward>(scene, board, 2, false, toGoal);
    auto failTree = BuildMoveTree<BtTaskMoveTo>(scene, board, 3, true, toGoal);
    REQUIRE(moveTree);
    REQUIRE(directTree);
    REQUIRE(failTree);
    scene.control.For("Next").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*moveTree.Value(), "Move", "BtTaskMoveTo: Goal"));
    CHECK(DescriptionIs(*directTree.Value(), "Move", "BtTaskMoveDirectlyToward: Goal"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d end(300.0, MoveLineY, 0.0);
    auto fillGoal = [](const Vec3d& goal) noexcept {
        return [goal](BlackboardComponent& value) noexcept {
            return value.SetValueAsVector(BlackboardKey{0}, goal);
        };
    };

    // 위치 이동.
    const MoveAgent agent = SpawnMoveAgent(world, start);
    REQUIRE(!agent.tasks.IsNull());
    const ObjectHandle brain = RunMoveTree(world, agent, moveTree.Value(), fillGoal(end));
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    CHECK(task->Owner() == brain);
    CHECK(task->Priority() == AiTaskPriority::AutonomousAi);
    CHECK(task->InstanceName() == BehaviorName(world));
    CHECK(task->RequiredResources() ==
          GameplayResourceSet::Of(AiResourceMovement).AddId(AiResourceLogic));
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().usePathfinding);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().goalLocation.HasValue());
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(AgentStatus(world, agent) == PathFollowingStatus::Moving);
    CHECK(NodeStatus(world, brain, "Move") == BtTaskStatus::Active);
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, agent), end) < MoveAgentRadius * 2.0);
    CHECK(TaskEntries(world, brain) == 0);
    CHECK(QueueSize(world, agent) == 0);

    // 이미 도착.
    scene.events.Clear();
    const MoveAgent atGoal = SpawnMoveAgent(world, start);
    const ObjectHandle atGoalBrain = RunMoveTree(world, atGoal, moveTree.Value(), fillGoal(start));
    REQUIRE(!atGoalBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, atGoalBrain) == 0);
    CHECK(QueueSize(world, atGoal) == 0);

    // navmesh 밖 목표는 실패한다(selector가 다음 task로 간다).
    scene.events.Clear();
    const MoveAgent unreachable = SpawnMoveAgent(world, start);
    const ObjectHandle failBrain = RunMoveTree(world, unreachable, failTree.Value(),
                                               fillGoal(Vec3d(end.x, end.y, MoveOffNavmeshHeight)));
    REQUIRE(!failBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, failBrain) == 0);
    CHECK(AgentStatus(world, unreachable) == PathFollowingStatus::Idle);

    // 경로 찾기 없이 곧장 간다.
    scene.events.Clear();
    const MoveAgent direct = SpawnMoveAgent(world, start);
    const ObjectHandle directBrain = RunMoveTree(world, direct, directTree.Value(), fillGoal(end));
    REQUIRE(!directBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> directTask = QueuedTask(world, direct);
    REQUIRE(directTask);
    CHECK(!static_cast<AiTaskMoveTo&>(*directTask).MoveRequest().usePathfinding);
    directTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, direct), end) < MoveAgentRadius * 2.0);
}

// 8.12절: Actor 목표 — trackMovingGoal이면 Actor 요청, 아니면 그 위치. 빈 key는 Warning 뒤 실패,
// controller가 없으면 Error 뒤 실패.
TEST(BtTaskMoveTo_Actor) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto toTarget = [&](BtTaskMoveTo& data) noexcept {
        data.blackboardKey.selectedKeyName = scene.N("Target");
    };
    // 성공하면 Next로(sequence), 실패하면 Next로(selector).
    auto tracked = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, toTarget);
    auto fixed = BuildMoveTree<BtTaskMoveTo>(scene, board, 2, false, [&](BtTaskMoveTo& data) {
        toTarget(data);
        data.trackMovingGoal.defaultValue = false;
    });
    auto fallback = BuildMoveTree<BtTaskMoveTo>(scene, board, 3, true, toTarget);
    REQUIRE(tracked);
    REQUIRE(fixed);
    REQUIRE(fallback);
    scene.control.For("Next").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*tracked.Value(), "Move", "BtTaskMoveTo: Target"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d end(300.0, MoveLineY, 0.0);
    const ObjectHandle marker = SpawnMarker(world, end);
    REQUIRE(!marker.IsNull());
    auto fillTarget = [](ObjectHandle target) noexcept {
        return [target](BlackboardComponent& value) noexcept {
            return value.SetValueAsObject(BlackboardKey{1}, target);
        };
    };

    const MoveAgent follower = SpawnMoveAgent(world, start);
    const ObjectHandle followBrain =
        RunMoveTree(world, follower, tracked.Value(), fillTarget(marker));
    REQUIRE(!followBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, follower);
    REQUIRE(task);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequest().goalActor == marker);
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, follower), end) < MoveAgentRadius * 3.0);

    scene.events.Clear();
    const MoveAgent placed = SpawnMoveAgent(world, start);
    const ObjectHandle placedBrain = RunMoveTree(world, placed, fixed.Value(), fillTarget(marker));
    REQUIRE(!placedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> placedTask = QueuedTask(world, placed);
    REQUIRE(placedTask);
    CHECK(static_cast<AiTaskMoveTo&>(*placedTask).MoveRequest().goalActor.IsNull());
    CHECK(static_cast<AiTaskMoveTo&>(*placedTask).MoveRequest().goalLocation.HasValue());
    placedTask.Reset();
    StopBrain(world, placedBrain);

    // 빈 key.
    scene.events.Clear();
    const MoveAgent empty = SpawnMoveAgent(world, start);
    const ObjectHandle emptyBrain =
        RunMoveTree(world, empty, fallback.Value(), fillTarget(ObjectHandle{}));
    REQUIRE(!emptyBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(logs.Count(LogLevel::Warning, EmptyActorTemplate) >= 1);
    CHECK(TaskEntries(world, emptyBrain) == 0);

    // controller 없음.
    scene.events.Clear();
    const ObjectHandle orphan = RunWithoutController(world, fallback.Value());
    REQUIRE(!orphan.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(logs.Count(LogLevel::Error, MissingControllerTemplate) >= 1);
}

// 8.12절: key 관찰 — 허용 오차 안 바뀜은 그대로, 밖이면 같은 task로 새 이동(Info). 더 높은
// Movement 주장이 task를 멈추면 노드는 기다리고 풀리면 끝까지 간다. 멈추면 task가 끝나고 표·
// 대기열이 빈다.
TEST(BtTaskMoveTo_ObserveAndAbort) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto observed = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, [&](BtTaskMoveTo& data) {
        data.blackboardKey.selectedKeyName = scene.N("Goal");
        data.observeBlackboardValue = true;
    });
    REQUIRE(observed);
    scene.control.For("Next").result = BtNodeResult::InProgress;

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-600.0, MoveLineY, 0.0);
    const Vec3d far(600.0, MoveLineY, 0.0);
    const Vec3d other(100.0, MoveLineY, 0.0);
    auto fillGoal = [far](BlackboardComponent& value) noexcept {
        return value.SetValueAsVector(BlackboardKey{0}, far);
    };

    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain = RunMoveTree(world, agent, observed.Value(), fillGoal);
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    const GameplayTaskId firstId = task->Id();
    const AiRequestId firstMove = static_cast<AiTaskMoveTo&>(*task).MoveRequestId();

    REQUIRE(SetGoal(world, agent, far + Vec3d(0.0, MoveSmallShift, 0.0)));
    fixture.Frames(1);
    CHECK(logs.Count(LogLevel::Info, MovingAgainTemplate) == 0);
    CHECK(static_cast<AiTaskMoveTo&>(*task).MoveRequestId() == firstMove);

    REQUIRE(SetGoal(world, agent, other));
    fixture.Frames(1);
    CHECK(logs.Count(LogLevel::Info, MovingAgainTemplate) == 1);
    SharedPtr<GameplayTask> again = QueuedTask(world, agent);
    REQUIRE(again);
    CHECK(again->Id() == firstId);
    CHECK(static_cast<AiTaskMoveTo&>(*again).MoveRequestId() != firstMove);
    CHECK(TaskEntries(world, brain) == 1);
    again.Reset();
    task.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, agent), other) < MoveAgentRadius * 2.0);

    // 멈춤과 이어감.
    scene.events.Clear();
    const MoveAgent paused = SpawnMoveAgent(world, start);
    const ObjectHandle pausedBrain = RunMoveTree(world, paused, observed.Value(), fillGoal);
    REQUIRE(!pausedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> pausedTask = QueuedTask(world, paused);
    REQUIRE(pausedTask);
    ClaimMovement(world, paused, true);
    CHECK(pausedTask->IsPaused());
    fixture.Frames(MoveStartFrames);
    CHECK(NodeStatus(world, pausedBrain, "Move") == BtTaskStatus::Active);
    CHECK(TaskEntries(world, pausedBrain) == 1);
    CHECK(Ran(scene, "Next") == 0);
    ClaimMovement(world, paused, false);
    CHECK(pausedTask->IsActive());
    pausedTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, paused), far) < MoveAgentRadius * 2.0);

    // 멈추면 이동이 끝난다.
    const MoveAgent stopped = SpawnMoveAgent(world, start);
    const ObjectHandle stoppedBrain = RunMoveTree(world, stopped, observed.Value(), fillGoal);
    REQUIRE(!stoppedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> stoppedTask = QueuedTask(world, stopped);
    REQUIRE(stoppedTask);
    StopBrain(world, stoppedBrain);
    CHECK(stoppedTask->IsFinished());
    CHECK(TaskEntries(world, stoppedBrain) == 0);
    CHECK(QueueSize(world, stopped) == 0);
    fixture.Frames(1);
    CHECK(AgentStatus(world, stopped) == PathFollowingStatus::Idle);
}

// 8.10·8.12절: GameplayTaskBase — 기다리면 task 끝이 노드를 끝내고(결과는
// DetermineGameplayTaskResult), 멈춘 task는 표에 남고, 기다리지 않으면 즉시 결과다. 중단은 기다리면
// 취소, 아니면 owner 끝 표시(대기열 task는 노드 끝이 끝낸다). controller가 없으면 Error 뒤 실패.
TEST(BtTaskGameplayTaskBase_OwnerRouting) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto build = [&](uint64 id, bool selectorRoot, auto&& configure) noexcept {
        return BuildMoveTree<ai_fixture::TestGameplayTask>(scene, board, id, selectorRoot,
                                                           configure);
    };
    auto waiting = build(1, false, [](ai_fixture::TestGameplayTask&) noexcept {});
    auto failing = build(2, true, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.finishResult = BtNodeResult::Failed;
    });
    auto instant = build(3, false, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.waitForGameplayTask.defaultValue = false;
        data.finishOnActivate = true;
    });
    auto unwaited = build(4, false, [](ai_fixture::TestGameplayTask& data) noexcept {
        data.waitForGameplayTask.defaultValue = false;
    });
    REQUIRE(waiting);
    REQUIRE(failing);
    REQUIRE(instant);
    REQUIRE(unwaited);
    scene.control.For("Next").result = BtNodeResult::InProgress;

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d start(0.0, MoveLineY, 0.0);
    auto noFill = [](BlackboardComponent&) noexcept { return true; };

    // 기다림·멈춤·끝.
    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain = RunMoveTree(world, agent, waiting.Value(), noFill);
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    CHECK(task->Owner() == brain);
    CHECK(task->IsActive());
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(logs.Count(LogLevel::Info, ReadyTemplate) >= 1);
    ClaimMovement(world, agent, true);
    CHECK(task->IsPaused());
    fixture.Frames(MoveStartFrames);
    CHECK(TaskEntries(world, brain) == 1);
    CHECK(NodeStatus(world, brain, "Move") == BtTaskStatus::Active);
    ClaimMovement(world, agent, false);
    CHECK(task->IsActive());
    task->EndTask();
    CHECK(TaskEntries(world, brain) == 0);
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    task.Reset();

    // 결과 바꿈(selector가 다음 task로 간다).
    scene.events.Clear();
    const MoveAgent failAgent = SpawnMoveAgent(world, start);
    const ObjectHandle failBrain = RunMoveTree(world, failAgent, failing.Value(), noFill);
    REQUIRE(!failBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> failTask = QueuedTask(world, failAgent);
    REQUIRE(failTask);
    failTask->EndTask();
    failTask.Reset();
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));

    // 기다리지 않고 바로 끝남.
    scene.events.Clear();
    const MoveAgent instantAgent = SpawnMoveAgent(world, start);
    const ObjectHandle instantBrain = RunMoveTree(world, instantAgent, instant.Value(), noFill);
    REQUIRE(!instantBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(TaskEntries(world, instantBrain) == 0);

    // 기다리면 중단이 task를 취소한다.
    const MoveAgent cancelAgent = SpawnMoveAgent(world, start);
    const ObjectHandle cancelBrain = RunMoveTree(world, cancelAgent, waiting.Value(), noFill);
    REQUIRE(!cancelBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> cancelled = QueuedTask(world, cancelAgent);
    REQUIRE(cancelled);
    StopBrain(world, cancelBrain);
    CHECK(cancelled->IsFinished());
    CHECK(!cancelled->HasOwnerFinished());
    CHECK(TaskEntries(world, cancelBrain) == 0);

    // 기다리지 않으면 중단은 owner 끝 표시만 하고, 대기열 task는 노드가 끝날 때 끝난다
    // (AutonomousAi task는 늘 Logic을 필요 자원으로 가져 대기열에 든다 — 7.7절).
    const MoveAgent endAgent = SpawnMoveAgent(world, start);
    const ObjectHandle endBrain = RunMoveTree(world, endAgent, unwaited.Value(), noFill);
    REQUIRE(!endBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> ended = QueuedTask(world, endAgent);
    REQUIRE(ended);
    StopBrain(world, endBrain);
    CHECK(ended->IsFinished());
    CHECK(ended->HasOwnerFinished());
    CHECK(QueueSize(world, endAgent) == 0);

    // controller 없음.
    const ObjectHandle orphan = RunWithoutController(world, waiting.Value());
    REQUIRE(!orphan.IsNull());
    fixture.Frames(MoveStartFrames);
    CHECK(logs.Count(LogLevel::Error, NoControllerTaskTemplate) >= 1);
    CHECK(TaskEntries(world, orphan) == 0);
}

// 8.11절: AI 설정 기본값·검사, ApplyAiSettings가 MoveTo 노드 기본값을 채움, 설정 문맥 없는 World.
TEST(AiSettings_MoveDefaults) {
    MoveNodeLogs logs;
    SystemAllocator allocator;
    AiSettings settings;
    CHECK(settings.acceptanceRadius == AiMoveDefaults::AcceptanceRadius);
    CHECK(settings.finishMoveOnGoalOverlap == AiMoveDefaults::FinishMoveOnGoalOverlap);
    CHECK(settings.acceptPartialPaths == AiMoveDefaults::AcceptPartialPaths);
    CHECK(settings.allowStrafing == AiMoveDefaults::AllowStrafing);
    CHECK(AiSettings::Validate(settings));

    AiSettings negative;
    negative.acceptanceRadius = -1.0;
    CHECK(AiSettings::Validate(negative).Error() == ErrorCode::InvalidArgument);
    AiSettings notNumber;
    notNumber.acceptanceRadius = platform::PlatformMath::QuietNaN<double>();
    CHECK(AiSettings::Validate(notNumber).Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Warning, SettingsRejectedTemplate) == 2);

    BtTaskMoveTo node(allocator);
    CHECK(node.acceptableRadius.defaultValue ==
          static_cast<float>(AiMoveDefaults::AcceptanceRadius));
    CHECK(node.observedBlackboardValueTolerance.defaultValue ==
          static_cast<float>(AiMoveDefaults::AcceptanceRadius *
                             AiMoveDefaults::ObservedValueToleranceScale));
    CHECK(!node.allowStrafe.defaultValue);
    CHECK(node.allowPartialPath.defaultValue);
    CHECK(node.reachTestIncludesAgentRadius.defaultValue);
    CHECK(node.reachTestIncludesGoalRadius.defaultValue);
    CHECK(node.trackMovingGoal.defaultValue);
    CHECK(node.requireNavigableEndLocation.defaultValue);
    CHECK(node.projectGoalLocation.defaultValue);
    CHECK(!node.startFromPreviousPath.defaultValue);
    CHECK(!node.observeBlackboardValue);
    CHECK(!node.overrideFilter);

    AiSettings project;
    project.acceptanceRadius = SettingsRadius;
    project.finishMoveOnGoalOverlap = false;
    project.acceptPartialPaths = false;
    project.allowStrafing = true;
    node.ApplyAiSettings(project);
    CHECK(node.acceptableRadius.defaultValue == static_cast<float>(SettingsRadius));
    CHECK(node.observedBlackboardValueTolerance.defaultValue ==
          static_cast<float>(SettingsRadius * AiMoveDefaults::ObservedValueToleranceScale));
    CHECK(node.allowStrafe.defaultValue);
    CHECK(!node.allowPartialPath.defaultValue);
    CHECK(!node.reachTestIncludesAgentRadius.defaultValue);
    CHECK(!node.reachTestIncludesGoalRadius.defaultValue);

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    CHECK(AiSettings::Find(fixture.Current()) == nullptr);
}

// EngineRuntime 42.23절: crowd AI 컨트롤러의 BT MoveTo(AiTaskMoveTo)는 crowd 경로 추종으로 가서
// 목표에 닿고 끝 메시지로 task를 끝낸다. crowd 이동 방향은 crowd 갱신 hook만 정한다.
TEST(BtTaskMoveTo_CrowdAiController) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = MoveBoard(scene);
    REQUIRE(!board.IsNull());
    auto moveTree = BuildMoveTree<BtTaskMoveTo>(scene, board, 1, false, [&](auto& data) noexcept {
        data.blackboardKey.selectedKeyName = scene.N("Goal");
    });
    REQUIRE(moveTree);
    scene.control.For("Next").result = BtNodeResult::InProgress;

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    // crowd는 navmesh를 지은 다음 Tick에 생긴다 — 빙의(등록) 전에 흘려 보낸다.
    fixture.Frames(MoveStartFrames);
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d end(300.0, MoveLineY, 0.0);
    const MoveAgent agent = SpawnMoveAgent<CrowdAiController>(world, start);
    REQUIRE(!agent.pathFollowing.IsNull());
    auto enabled = world.With<CrowdFollowingComponent>(
        agent.pathFollowing,
        [](CrowdFollowingComponent& value) noexcept { return value.IsCrowdSimulationEnabled(); });
    REQUIRE(enabled);
    CHECK(enabled.Value());
    const ObjectHandle brain =
        RunMoveTree(world, agent, moveTree.Value(), [end](BlackboardComponent& value) noexcept {
            return value.SetValueAsVector(BlackboardKey{0}, end);
        });
    REQUIRE(!brain.IsNull());
    fixture.Frames(MoveStartFrames);
    CHECK(AgentStatus(world, agent) == PathFollowingStatus::Moving);
    auto direction = world.With<CrowdFollowingComponent>(
        agent.pathFollowing,
        [](CrowdFollowingComponent& value) noexcept { return value.CrowdAgentMoveDirection(); });
    REQUIRE(direction);
    CHECK(direction.Value().x > 0.0);
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }));
    CHECK(MoveDistance2D(AgentFeet(world, agent), end) < MoveAgentRadius * 2.0);
    CHECK(QueueSize(world, agent) == 0);
}

} // namespace rocks::test::ai_bt_run::bt_move_test::bt_move_node_tests_file
