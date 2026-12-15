#include <Ai/Tests/BtMoveTestSupport.h>

#include <Ai/AiDistanceType.generated.h>
#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/BtService.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConeCheck.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConeCheck.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorDoesPathExist.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorDoesPathExist.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsAtLocation.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsAtLocation.h>
#include <Ai/DataProviders/AiDataProviderRandom.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/DataProviders/AiDataProviderRandom.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorKeepInCone.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorKeepInCone.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorReachedMoveGoal.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorReachedMoveGoal.h>
#include <Ai/BehaviorTree/Services/BtServiceBlackboardBase.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceDefaultFocus.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceDefaultFocus.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRotateToFaceBlackboardEntry.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRotateToFaceBlackboardEntry.h>
#include <Gameplay/Ai/AiFocusPriority.h>

// AI4b2 시험이다(Docs/Design/AiRuntime 8.15절): cone 조건과 Tick 재평가, KeepInCone Self 중단,
// 경로 있음 질의 세 방식, 위치 도착 판정과 이동 끝, 바라보기 task의 focus와 정리, 기본 focus
// service.
namespace rocks::test::ai_bt_run::bt_move_test::bt_spatial_node_tests_file {

// 공간 board: Goal(Vector 0), Target(Object Actor 1), SelfActor(Object Actor 2), Facing(Rotator 3).
constexpr BlackboardKey GoalKey{0};
constexpr BlackboardKey TargetKey{1};
constexpr BlackboardKey FacingKey{3};
// 시험 위치(cm)다.
constexpr double SpatialAhead = 300.0;
// 시험 회전(도)이다.
constexpr double SpatialTurnYaw = 90.0;
// IsAtLocation 매개변수 반경 시험의 provider 반경(cm)이다(목표까지 600보다 크다).
constexpr float ParametrizedRadius = 700.0f;

ObjectHandle SpatialBoard(ai_bt_test::TreeEnv& scene) noexcept {
    const ObjectHandle board = scene.Board(1);
    if (!scene.AddKey(board, "Goal", BlackboardKeyKind::Vector) ||
        !scene.AddKey(board, "Target", BlackboardKeyKind::Object) ||
        !scene.AddKey(board, BlackboardData::SelfKeyName, BlackboardKeyKind::Object) ||
        !scene.AddKey(board, "Facing", BlackboardKeyKind::Rotator)) {
        return {};
    }

    BlackboardData* data = scene.Get<BlackboardData>(board);
    data->keys[1].keyType.baseClass = TypeIdOf<Actor>();
    data->keys[2].keyType.baseClass = TypeIdOf<Actor>();
    return board;
}

// Root(selector) [Yes(decorator D, 끝나지 않음), No(끝나지 않음)] 트리를 만든다.
template <class D, class Configure>
Result<SharedPtr<const BehaviorTreeTemplateSet>> DecoratedTree(ai_bt_test::TreeEnv& scene,
                                                               ObjectHandle board, uint64 id,
                                                               Configure&& configure) noexcept {
    const ObjectHandle tree = scene.Tree(id);
    const ObjectHandle root = scene.Node<BtSelector>(tree, "Root");
    const ObjectHandle yes = MakeTask(scene, tree, "Yes");
    const ObjectHandle decorator = scene.Node<D>(tree, "Check");
    if (D* data = scene.Get<D>(decorator); data != nullptr) {
        configure(*data);
    }

    if (!scene.SetRoot(tree, root) || !scene.SetBoard(tree, board) ||
        !scene.AddDecorator<BtTaskNode>(yes, decorator) || !scene.AddChild(root, yes) ||
        !scene.AddChild(root, MakeTask(scene, tree, "No"))) {
        return Result<SharedPtr<const BehaviorTreeTemplateSet>>::Failure(
            ErrorCode::InvalidArgument);
    }

    return scene.Build(tree);
}

// controller blackboard에 쓴다.
template <class Function>
bool OnAgentBoard(World& world, const MoveAgent& agent, Function&& function) noexcept {
    auto board = world.With<AiController>(
        agent.ai, [](AiController& value) noexcept { return value.Blackboard(); });
    if (!board) {
        return false;
    }

    auto done = world.With<BlackboardComponent>(board.Value(), Forward<Function>(function));
    return static_cast<bool>(done);
}

bool MoveMarker(World& world, ObjectHandle marker, const Vec3d& at) noexcept {
    auto root =
        world.With<Actor>(marker, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return false;
    }

    auto moved = world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
        return scene.SetRelativeLocation(at).IsOk();
    });
    return moved && moved.Value();
}

// controller focus 칸 priority의 actor·점이다.
ObjectHandle FocusActorOf(World& world, const MoveAgent& agent, uint8 priority) noexcept {
    auto actor = world.With<AiController>(agent.ai, [priority](AiController& value) noexcept {
        return value.FocusActorForPriority(priority);
    });
    return actor ? actor.Value() : ObjectHandle{};
}

Optional<Vec3d> FocalOf(World& world, const MoveAgent& agent, uint8 priority) noexcept {
    auto focal = world.With<AiController>(agent.ai, [priority](AiController& value) noexcept {
        return value.FocalPointForPriority(priority);
    });
    return focal ? focal.Value() : Optional<Vec3d>();
}

void FaceControllerYaw(World& world, const MoveAgent& agent) noexcept {
    CHECK(world.With<Pawn>(agent.pawn, [](Pawn& value) noexcept {
        value.SetUseControllerRotation(false, true, false);
    }));
}

auto NoFill() noexcept {
    return [](BlackboardComponent&) noexcept { return true; };
}

auto FillGoal(const Vec3d& goal) noexcept {
    return [goal](BlackboardComponent& value) noexcept {
        return value.SetValueAsVector(GoalKey, goal);
    };
}

auto FillTarget(ObjectHandle target) noexcept {
    return [target](BlackboardComponent& value) noexcept {
        return value.SetValueAsObject(TargetKey, target);
    };
}

// 8.13절: ConeCheck — Pawn 앞(방향 None은 origin 회전) cone 안이면 Yes, 결과가 바뀌면 Tick이
// 다시 평가한다. KeepInCone — observed가 처음 방향 cone을 벗어나면 Self 중단으로 가지를 떠난다.
TEST(BtDecoratorConeCheck_KeepInCone) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = SpatialBoard(scene);
    REQUIRE(!board.IsNull());
    auto cone = DecoratedTree<BtDecoratorConeCheck>(
        scene, board, 1, [&](BtDecoratorConeCheck& data) noexcept {
            data.coneOrigin.selectedKeyName = scene.N(BlackboardData::SelfKeyName);
            data.observed.selectedKeyName = scene.N("Goal");
            data.flowAbortMode = BtFlowAbortMode::Both;
        });
    auto keep = DecoratedTree<BtDecoratorKeepInCone>(
        scene, board, 2, [&](BtDecoratorKeepInCone& data) noexcept {
            data.observed.selectedKeyName = scene.N("Target");
        });
    // 방향 key 이름이 있는데 풀리지 않으면 origin 회전으로 대신하지 않고 거짓이다(UE).
    auto lost = DecoratedTree<BtDecoratorConeCheck>(
        scene, board, 3, [&](BtDecoratorConeCheck& data) noexcept {
            data.coneOrigin.selectedKeyName = scene.N(BlackboardData::SelfKeyName);
            data.coneDirection.selectedKeyName = scene.N("MissingDirection");
            data.observed.selectedKeyName = scene.N("Goal");
        });
    REQUIRE(cone);
    REQUIRE(keep);
    REQUIRE(lost);
    scene.control.For("Yes").result = BtNodeResult::InProgress;
    scene.control.For("No").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*cone.Value(), "Check",
                        "BtDecoratorConeCheck: is Goal in +- 45.00 degrees SelfActor-None cone"));
    CHECK(DescriptionIs(*keep.Value(), "Check",
                        "BtDecoratorKeepInCone: Target in +- 45.00 degree cone of initial "
                        "direction [SelfActor-Target]"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d start(0.0, MoveLineY, 0.0);

    // cone 안 → Yes, 뒤로 옮기면 Tick이 Yes를 끊고 No로 간다.
    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain =
        RunMoveTree(world, agent, cone.Value(), FillGoal(start + Vec3d(SpatialAhead, 0.0, 0.0)));
    REQUIRE(!brain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Yes") == 1; }, MoveStartFrames));
    CHECK(Ran(scene, "No") == 0);
    REQUIRE(OnAgentBoard(world, agent, FillGoal(start - Vec3d(SpatialAhead, 0.0, 0.0))));
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "No") == 1; }, MoveStartFrames));
    StopBrain(world, brain);

    // KeepInCone: 벗어나면 Self 중단으로 가지를 떠난다.
    scene.events.Clear();
    const ObjectHandle marker = SpawnMarker(world, start + Vec3d(SpatialAhead, 0.0, 0.0));
    REQUIRE(!marker.IsNull());
    const MoveAgent keeper = SpawnMoveAgent(world, start);
    const ObjectHandle keepBrain = RunMoveTree(world, keeper, keep.Value(), FillTarget(marker));
    REQUIRE(!keepBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Yes") == 1; }, MoveStartFrames));
    fixture.Frames(MoveStartFrames);
    CHECK(Ran(scene, "Yes") == 1);
    REQUIRE(MoveMarker(world, marker, start + Vec3d(0.0, SpatialAhead, 0.0)));
    // Self 중단은 Failed로 이어져 selector가 다음 자식으로 간다(UE RequestExecution(decorator)).
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "No") == 1; }, MoveStartFrames));
    ExpectTrace(scene.events, ExecuteBit | AbortBit, "Yes! Yesx No!", __LINE__);
    StopBrain(world, keepBrain);

    scene.events.Clear();
    const MoveAgent blind = SpawnMoveAgent(world, start);
    const ObjectHandle blindBrain =
        RunMoveTree(world, blind, lost.Value(), FillGoal(start + Vec3d(SpatialAhead, 0.0, 0.0)));
    REQUIRE(!blindBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "No") == 1; }, MoveStartFrames));
    CHECK(Ran(scene, "Yes") == 0);
}

// 8.13절: DoesPathExist — 세 질의 방식의 있음·없음, filter, controller 없으면 거짓.
TEST(BtDecoratorDoesPathExist) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = SpatialBoard(scene);
    REQUIRE(!board.IsNull());
    auto query = [&](uint64 id, BtPathExistenceQueryType type, bool blocked) noexcept {
        return DecoratedTree<BtDecoratorDoesPathExist>(
            scene, board, id, [&](BtDecoratorDoesPathExist& data) noexcept {
                data.blackboardKeyB.selectedKeyName = scene.N("Goal");
                data.pathQueryType.defaultValue = static_cast<uint8>(type);
                data.overrideFilter = blocked;
                data.filter.excludeFlags = NavAllPolyFlags;
            });
    };
    auto hierarchical = query(1, BtPathExistenceQueryType::HierarchicalQuery, false);
    auto regular = query(2, BtPathExistenceQueryType::RegularPathFinding, false);
    auto raycast = query(3, BtPathExistenceQueryType::NavmeshRaycast2D, false);
    auto filtered = query(4, BtPathExistenceQueryType::RegularPathFinding, true);
    REQUIRE(hierarchical);
    REQUIRE(regular);
    REQUIRE(raycast);
    REQUIRE(filtered);
    scene.control.For("Yes").result = BtNodeResult::InProgress;
    scene.control.For("No").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(
        *hierarchical.Value(), "Check",
        "BtDecoratorDoesPathExist: Find path from SelfActor to Goal (mode:HierarchicalQuery)"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d reachable(300.0, MoveLineY, 0.0);
    const Vec3d unreachable(300.0, MoveLineY, MoveOffNavmeshHeight);
    auto expect = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set, const Vec3d& goal,
                      StringView branch) noexcept {
        scene.events.Clear();
        const MoveAgent agent = SpawnMoveAgent(world, start);
        const ObjectHandle brain = RunMoveTree(world, agent, set, FillGoal(goal));
        CHECK(!brain.IsNull());
        CHECK(
            fixture.RunUntil([&]() noexcept { return Ran(scene, branch) == 1; }, MoveStartFrames));
        StopBrain(world, brain);
    };
    expect(hierarchical.Value(), reachable, "Yes");
    expect(hierarchical.Value(), unreachable, "No");
    expect(regular.Value(), reachable, "Yes");
    expect(regular.Value(), unreachable, "No");
    expect(raycast.Value(), reachable, "Yes");
    // raycast는 2D라 높이가 아니라 navmesh 밖 XY로 막힌다.
    expect(raycast.Value(), Vec3d(MoveFloorHalf + SpatialAhead, MoveLineY, 0.0), "No");
    expect(filtered.Value(), reachable, "No");

    // filter 대상이 없으면 navmesh 기본 filter다(controller 기본 filter는 MoveTo 계열만 — UE).
    {
        scene.events.Clear();
        const MoveAgent agent = SpawnMoveAgent(world, start);
        SystemAllocator filterAllocator;
        NavQueryFilter blockAll(filterAllocator);
        blockAll.excludeFlags = NavAllPolyFlags;
        REQUIRE(world.With<AiController>(agent.ai, [&](AiController& ai) noexcept {
            return ai.SetDefaultNavigationFilter(&blockAll);
        }));
        const ObjectHandle brain = RunMoveTree(world, agent, regular.Value(), FillGoal(reachable));
        REQUIRE(!brain.IsNull());
        CHECK(fixture.RunUntil([&]() noexcept { return Ran(scene, "Yes") == 1; }, MoveStartFrames));
        StopBrain(world, brain);
    }

    // controller가 없으면 거짓이다.
    scene.events.Clear();
    const ObjectHandle orphan = RunWithoutController(world, hierarchical.Value());
    REQUIRE(!orphan.IsNull());
    CHECK(fixture.RunUntil([&]() noexcept { return Ran(scene, "No") == 1; }, MoveStartFrames));
}

// 8.13절: IsAtLocation — 경로 기반 도착과 기하(3D·2D·Z) 판정, 무효 위치. ReachedMoveGoal —
// 이동이 목표에 닿아 끝난 뒤만 참.
TEST(BtDecoratorIsAtLocation_ReachedMoveGoal) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = SpatialBoard(scene);
    REQUIRE(!board.IsNull());
    auto atLocation = [&](uint64 id, bool pathBased, AiDistanceType type) noexcept {
        return DecoratedTree<BtDecoratorIsAtLocation>(
            scene, board, id, [&](BtDecoratorIsAtLocation& data) noexcept {
                data.blackboardKey.selectedKeyName = scene.N("Goal");
                data.pathFindingBasedTest.defaultValue = pathBased;
                data.geometricDistanceType = type;
            });
    };
    auto pathTree = atLocation(1, true, AiDistanceType::Distance3D);
    auto flat = atLocation(2, false, AiDistanceType::Distance2D);
    auto full = atLocation(3, false, AiDistanceType::Distance3D);
    auto height = atLocation(4, false, AiDistanceType::DistanceZ);
    // 매개변수 반경(11.12절): binding 0이면 없음, 1이면 Random min = max = 700, 2면
    // QueryParams(질의 밖 → 0). use가 꺼지면 provider를 무시한다.
    auto parametrized = [&](uint64 id, bool use, int32 binding, float staticRadius) noexcept {
        return DecoratedTree<BtDecoratorIsAtLocation>(
            scene, board, id, [&](BtDecoratorIsAtLocation& data) noexcept {
                data.blackboardKey.selectedKeyName = scene.N("Goal");
                data.pathFindingBasedTest.defaultValue = false;
                data.geometricDistanceType = AiDistanceType::Distance2D;
                data.acceptableRadius = staticRadius;
                data.useParametrizedRadius = use;
                TypeRegistry& types = scene.registry.Types();
                if (binding == 1 && data.parametrizedAcceptableRadius.binding
                                        .Emplace<AiDataProviderRandom>(types, scene.env.allocator)
                                        .IsOk()) {
                    auto* random =
                        data.parametrizedAcceptableRadius.binding.Get<AiDataProviderRandom>();
                    random->min = ParametrizedRadius;
                    random->max = ParametrizedRadius;
                } else if (binding == 2) {
                    (void)data.parametrizedAcceptableRadius.binding
                        .Emplace<AiDataProviderQueryParams>(types, scene.env.allocator);
                }
            });
    };
    auto wide = parametrized(7, true, 1, 50.0f);
    auto ignored = parametrized(8, false, 1, 50.0f);
    // 정적 값(binding 없음)이면 acceptableRadius, QueryParams는 질의 밖이라 0이다.
    auto staticWide = parametrized(9, true, 0, ParametrizedRadius);
    auto queryZero = parametrized(10, true, 2, ParametrizedRadius);
    auto reached = DecoratedTree<BtDecoratorReachedMoveGoal>(
        scene, board, 5, [](BtDecoratorReachedMoveGoal&) noexcept {});
    // Root(sequence) [Move(Goal), Done(ReachedMoveGoal, 끝나지 않음)]
    const ObjectHandle moveTree = scene.Tree(6);
    const ObjectHandle moveRoot = scene.Node<BtSequence>(moveTree, "Root");
    const ObjectHandle move = scene.Node<BtTaskMoveTo>(moveTree, "Move");
    scene.Get<BtTaskMoveTo>(move)->blackboardKey.selectedKeyName = scene.N("Goal");
    const ObjectHandle done = MakeTask(scene, moveTree, "Done");
    REQUIRE(scene.SetRoot(moveTree, moveRoot));
    REQUIRE(scene.SetBoard(moveTree, board));
    REQUIRE(scene.AddDecorator<BtTaskNode>(
        done, scene.Node<BtDecoratorReachedMoveGoal>(moveTree, "Reached")));
    REQUIRE(scene.AddChild(moveRoot, move));
    REQUIRE(scene.AddChild(moveRoot, done));
    auto moved = scene.Build(moveTree);
    REQUIRE(pathTree);
    REQUIRE(flat);
    REQUIRE(full);
    REQUIRE(height);
    REQUIRE(reached);
    REQUIRE(moved);
    scene.control.For("Yes").result = BtNodeResult::InProgress;
    scene.control.For("No").result = BtNodeResult::InProgress;
    scene.control.For("Done").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*pathTree.Value(), "Check", "BtDecoratorIsAtLocation: Goal"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(BuildMoveFloor(world));
    const Vec3d start(-300.0, MoveLineY, 0.0);
    const Vec3d far(300.0, MoveLineY, 0.0);
    auto expect = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set, const Vec3d& goal,
                      StringView branch) noexcept {
        scene.events.Clear();
        const MoveAgent agent = SpawnMoveAgent(world, start);
        const ObjectHandle brain = RunMoveTree(world, agent, set, FillGoal(goal));
        CHECK(!brain.IsNull());
        CHECK(
            fixture.RunUntil([&]() noexcept { return Ran(scene, branch) == 1; }, MoveStartFrames));
        StopBrain(world, brain);
    };
    // 경로 기반: 발 위치에 있음·먼 곳은 아님·무효 위치는 아님.
    expect(pathTree.Value(), start, "Yes");
    expect(pathTree.Value(), far, "No");
    expect(pathTree.Value(), AiInvalidLocation, "No");
    // 기하: Pawn 중심은 발에서 반 높이(88) 위라 2D만 50 안이다.
    expect(flat.Value(), start, "Yes");
    expect(full.Value(), start, "No");
    expect(height.Value(), start, "No");
    // 600 떨어진 목표: provider 반경 700이면 안이고, provider를 쓰지 않으면 기본 50 밖이다.
    REQUIRE(wide);
    REQUIRE(ignored);
    expect(wide.Value(), far, "Yes");
    expect(ignored.Value(), far, "No");
    REQUIRE(staticWide);
    REQUIRE(queryZero);
    expect(staticWide.Value(), far, "Yes");
    expect(queryZero.Value(), far, "No");

    // 이동 전에는 ReachedMoveGoal이 거짓이다.
    expect(reached.Value(), start, "No");

    // 이동이 목표에 닿으면 Done이 실행된다.
    scene.events.Clear();
    const MoveAgent walker = SpawnMoveAgent(world, start);
    const ObjectHandle walkBrain = RunMoveTree(world, walker, moved.Value(), FillGoal(far));
    REQUIRE(!walkBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Done") == 1; }));
}

// 8.13절: RotateToFace — 이미 바라보면 바로 성공, 위치·Actor·회전 대상을 향해 돈 뒤 성공하고 자기
// focus를 지운다. 대상이 없으면 실패, 중단은 자기 focus만 지운다(남이 바꾼 focus는 둔다).
TEST(BtTaskRotateToFace) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = SpatialBoard(scene);
    REQUIRE(!board.IsNull());
    auto rotate = [&](uint64 id, StringView key, bool selectorRoot) noexcept {
        return BuildMoveTree<BtTaskRotateToFaceBlackboardEntry>(
            scene, board, id, selectorRoot, [&](BtTaskRotateToFaceBlackboardEntry& data) noexcept {
                data.blackboardKey.selectedKeyName = scene.N(key);
            });
    };
    auto toGoal = rotate(1, "Goal", false);
    auto toTarget = rotate(2, "Target", false);
    auto toFacing = rotate(3, "Facing", false);
    auto missing = rotate(4, "Target", true);
    REQUIRE(toGoal);
    REQUIRE(toTarget);
    REQUIRE(toFacing);
    REQUIRE(missing);
    scene.control.For("Next").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*toGoal.Value(), "Move", "BtTaskRotateToFaceBlackboardEntry: Goal"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d start(0.0, MoveLineY, 0.0);
    const Vec3d ahead = start + Vec3d(SpatialAhead, 0.0, 0.0);
    const Vec3d side = start + Vec3d(0.0, SpatialAhead, 0.0);

    // 이미 바라봄.
    const MoveAgent facing = SpawnMoveAgent(world, start);
    const ObjectHandle facingBrain = RunMoveTree(world, facing, toGoal.Value(), FillGoal(ahead));
    REQUIRE(!facingBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    CHECK(!FocalOf(world, facing, AiFocusPriority::Gameplay).HasValue());
    StopBrain(world, facingBrain);

    // 위치·Actor·회전 대상으로 돈다.
    auto turn = [&](const SharedPtr<const BehaviorTreeTemplateSet>& set, auto&& fill) noexcept {
        scene.events.Clear();
        const MoveAgent agent = SpawnMoveAgent(world, start);
        FaceControllerYaw(world, agent);
        const ObjectHandle brain = RunMoveTree(world, agent, set, fill);
        CHECK(!brain.IsNull());
        CHECK(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; },
                               MoveStartFrames * 4));
        CHECK(!FocalOf(world, agent, AiFocusPriority::Gameplay).HasValue());
        CHECK(FocusActorOf(world, agent, AiFocusPriority::Gameplay).IsNull());
        StopBrain(world, brain);
    };
    turn(toGoal.Value(), FillGoal(side));
    const ObjectHandle marker = SpawnMarker(world, start - Vec3d(SpatialAhead, 0.0, 0.0));
    REQUIRE(!marker.IsNull());
    turn(toTarget.Value(), FillTarget(marker));
    turn(toFacing.Value(), [](BlackboardComponent& value) noexcept {
        return value.SetValueAsRotator(FacingKey, Rotator<double>(0.0, SpatialTurnYaw, 0.0));
    });

    // 대상 없음은 실패한다.
    scene.events.Clear();
    const MoveAgent empty = SpawnMoveAgent(world, start);
    const ObjectHandle emptyBrain =
        RunMoveTree(world, empty, missing.Value(), FillTarget(ObjectHandle{}));
    REQUIRE(!emptyBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Next") == 1; }, MoveStartFrames));
    StopBrain(world, emptyBrain);

    // 돌지 않는 Pawn: 중단이 자기 focus를 지운다.
    scene.events.Clear();
    const MoveAgent stuck = SpawnMoveAgent(world, start);
    const ObjectHandle stuckBrain = RunMoveTree(world, stuck, toGoal.Value(), FillGoal(side));
    REQUIRE(!stuckBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    CHECK(NodeStatus(world, stuckBrain, "Move") == BtTaskStatus::Active);
    CHECK(FocalOf(world, stuck, AiFocusPriority::Gameplay).HasValue());
    StopBrain(world, stuckBrain);
    CHECK(!FocalOf(world, stuck, AiFocusPriority::Gameplay).HasValue());

    // 남이 바꾼 focus는 중단이 지우지 않는다.
    const MoveAgent shared = SpawnMoveAgent(world, start);
    const ObjectHandle sharedBrain = RunMoveTree(world, shared, toGoal.Value(), FillGoal(side));
    REQUIRE(!sharedBrain.IsNull());
    fixture.Frames(MoveStartFrames);
    const Vec3d other = start - Vec3d(0.0, SpatialAhead, 0.0);
    CHECK(world.With<AiController>(shared.ai, [&](AiController& value) noexcept {
        return value.SetFocalPoint(other, AiFocusPriority::Gameplay);
    }));
    StopBrain(world, sharedBrain);
    const Optional<Vec3d> kept = FocalOf(world, shared, AiFocusPriority::Gameplay);
    REQUIRE(kept.HasValue());
    CHECK(kept.Value() == other);
}

// 8.13절: DefaultFocus — 활성 동안 Default focus를 key 대상에 두고 key가 바뀌면 다시 두며,
// 비활성되면 자기 focus만 지운다. 무효 위치는 두지 않는다.
TEST(BtServiceDefaultFocus) {
    MoveNodeLogs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    const ObjectHandle board = SpatialBoard(scene);
    REQUIRE(!board.IsNull());
    auto focusTree = [&](uint64 id, StringView key) noexcept {
        const ObjectHandle tree = scene.Tree(id);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        const ObjectHandle hold = MakeTask(scene, tree, "Hold");
        const ObjectHandle service = scene.Node<BtServiceDefaultFocus>(tree, "Focus");
        scene.Get<BtServiceDefaultFocus>(service)->blackboardKey.selectedKeyName = scene.N(key);
        CHECK(scene.SetRoot(tree, root));
        CHECK(scene.SetBoard(tree, board));
        CHECK(scene.AddService<BtTaskNode>(hold, service));
        CHECK(scene.AddChild(root, hold));
        return scene.Build(tree);
    };
    auto actorFocus = focusTree(1, "Target");
    auto pointFocus = focusTree(2, "Goal");
    REQUIRE(actorFocus);
    REQUIRE(pointFocus);
    scene.control.For("Hold").result = BtNodeResult::InProgress;
    CHECK(DescriptionIs(*actorFocus.Value(), "Focus", "Set default focus to Target"));

    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const Vec3d start(0.0, MoveLineY, 0.0);
    const ObjectHandle first = SpawnMarker(world, start + Vec3d(SpatialAhead, 0.0, 0.0));
    const ObjectHandle second = SpawnMarker(world, start + Vec3d(0.0, SpatialAhead, 0.0));
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    const MoveAgent agent = SpawnMoveAgent(world, start);
    const ObjectHandle brain = RunMoveTree(world, agent, actorFocus.Value(), FillTarget(first));
    REQUIRE(!brain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Hold") == 1; }, MoveStartFrames));
    CHECK(FocusActorOf(world, agent, AiFocusPriority::Default) == first);
    REQUIRE(OnAgentBoard(world, agent, FillTarget(second)));
    CHECK(FocusActorOf(world, agent, AiFocusPriority::Default) == second);
    StopBrain(world, brain);
    CHECK(FocusActorOf(world, agent, AiFocusPriority::Default).IsNull());

    // 위치 focus, 남이 바꾼 focus는 둔다.
    scene.events.Clear();
    const Vec3d point = start + Vec3d(SpatialAhead, SpatialAhead, 0.0);
    const MoveAgent pointer = SpawnMoveAgent(world, start);
    const ObjectHandle pointBrain =
        RunMoveTree(world, pointer, pointFocus.Value(), FillGoal(point));
    REQUIRE(!pointBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Hold") == 1; }, MoveStartFrames));
    const Optional<Vec3d> focal = FocalOf(world, pointer, AiFocusPriority::Default);
    REQUIRE(focal.HasValue());
    CHECK(focal.Value() == point);
    const Vec3d other = start - Vec3d(SpatialAhead, 0.0, 0.0);
    CHECK(world.With<AiController>(pointer.ai, [&](AiController& value) noexcept {
        return value.SetFocalPoint(other, AiFocusPriority::Default);
    }));
    StopBrain(world, pointBrain);
    const Optional<Vec3d> kept = FocalOf(world, pointer, AiFocusPriority::Default);
    REQUIRE(kept.HasValue());
    CHECK(kept.Value() == other);

    // 무효 위치는 focus를 두지 않는다.
    scene.events.Clear();
    const MoveAgent unset = SpawnMoveAgent(world, start);
    const ObjectHandle unsetBrain = RunMoveTree(world, unset, pointFocus.Value(), NoFill());
    REQUIRE(!unsetBrain.IsNull());
    REQUIRE(fixture.RunUntil([&]() noexcept { return Ran(scene, "Hold") == 1; }, MoveStartFrames));
    CHECK(!FocalOf(world, unset, AiFocusPriority::Default).HasValue());
}

} // namespace rocks::test::ai_bt_run::bt_move_test::bt_spatial_node_tests_file
