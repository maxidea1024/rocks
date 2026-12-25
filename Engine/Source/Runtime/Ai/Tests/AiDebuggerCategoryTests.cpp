#include "AiDebuggerTestSupport.h"
#include "AiVariablesTestSupport.h"

#include <Ai/BehaviorTree/Tasks/BtTaskWait.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>

// 게임플레이 디버거의 AI 항목과 BehaviorTree 항목의 시험이다(Docs/Design/AiRuntime 15.3절, 15.4절).
namespace rocks::test::ai_bt_run::bt_move_test::ai_debugger_category_tests_file {

namespace {

using ai_debugger_test::DebuggerPanel;
using ai_debugger_test::NameOf;
using Shape = GameplayDebuggerShapeKind;

constexpr Color FailedColor(255, 165, 0);
constexpr Color PathColor(192, 192, 192);
constexpr Color PassedPathColor(100, 100, 100);
constexpr double PathHeight = 15.0;
const Vec3d MoveStart(-300.0, MoveLineY, 0.0);
const Vec3d MoveEnd(300.0, MoveLineY, 0.0);

// 목표까지 걷는 AI가 있는 바닥이다.
struct WalkingAi {
    WalkingAi() noexcept {
        const auto tree =
            BuildMoveTree<BtTaskMoveTo>(scene, MoveBoard(scene), 1, false, [&](BtTaskMoveTo& data) {
                data.blackboardKey.selectedKeyName = scene.N("Goal");
            });
        scene.control.For("Next").result = BtNodeResult::InProgress;
        if (!scene.registered || !tree || !fixture.Start() || !BuildMoveFloor(fixture.Current())) {
            platform::Fatal("Test field could not be made");
        }

        World& world = fixture.Current();
        agent = SpawnMoveAgent(world, MoveStart);
        brain = RunMoveTree(world, agent, tree.Value(), [](BlackboardComponent& value) noexcept {
            return value.SetValueAsVector(BlackboardKey{0}, MoveEnd);
        });
        fixture.Frames(MoveStartFrames);
        if (brain.IsNull() || AgentStatus(world, agent) != PathFollowingStatus::Moving) {
            platform::Fatal("Test agent does not move");
        }
    }

    ai_bt_test::TreeEnv scene;
    MoveFixture fixture;
    MoveAgent agent;
    ObjectHandle brain;
};

// 순서대로 Key00부터의 정수 key가 count개 있고 task 하나를 도는 AI다.
struct BlackboardAi {
    explicit BlackboardAi(uint32 count) noexcept {
        const ObjectHandle board = scene.Board(1);
        bool isMade = scene.registered;
        for (uint32 index = 0; index < count; ++index) {
            char name[16];
            FixedStringBuilder text(name);
            text.AppendFormat("Key{}{}", index / 10, index % 10);
            isMade = isMade && scene.AddKey(board, text.View(), BlackboardKeyKind::Int);
        }

        const ObjectHandle tree = scene.Tree(1);
        const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
        isMade = isMade && scene.SetRoot(tree, root) && scene.SetBoard(tree, board) &&
                 scene.AddChild(root, MakeTask(scene, tree, "Work"));
        scene.control.For("Work").result = BtNodeResult::InProgress;
        const auto built = scene.Build(tree);
        if (!isMade || !built || !fixture.Start()) {
            platform::Fatal("Test tree could not be made");
        }

        World& world = fixture.Current();
        agent = SpawnMoveAgent(world, Vec3d());
        brain =
            RunMoveTree(world, agent, built.Value(), [count](BlackboardComponent& value) noexcept {
                Result<void> set = Result<void>::Success();
                for (uint32 key = 0; set && key < count; ++key) {
                    set = value.SetValueAsInt(static_cast<BlackboardKey>(key),
                                              static_cast<int32>(key * 10));
                }

                return set;
            });
        fixture.Frames(1);
        if (brain.IsNull()) {
            platform::Fatal("Test tree could not be run");
        }
    }

    ai_bt_test::TreeEnv scene;
    MoveFixture fixture;
    MoveAgent agent;
    ObjectHandle brain;
};

} // namespace

// 모듈이 항목 다섯을 올린다. 자리와 처음 상태는 UE와 같다.
TEST(AiDebugger_IsOfferedByTheModule) {
    // 엔진이 모듈을 시작해야 목록이 있다.
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    auto* const catalog = ProcessModules().Services().Find<GameplayDebuggerCatalog>();
    REQUIRE(catalog != nullptr);
    SystemAllocator allocator;
    Array<GameplayDebuggerCategoryType> types(allocator);
    REQUIRE(catalog->Collect(types));
    struct Expected {
        StringView name;
        int32 slot = GameplayDebuggerAnySlot;
        bool enabledByDefault = false;
        bool needsTarget = false;
    };
    const Expected expected[] = {
        {.name = "AI", .slot = 1, .enabledByDefault = true, .needsTarget = false},
        {.name = "BehaviorTree", .slot = 2, .enabledByDefault = true, .needsTarget = true},
        {.name = "EQS", .needsTarget = true},
        {.name = "Perception", .needsTarget = true},
        {.name = "PerceptionSystem"}};
    for (const Expected& wanted : expected) {
        usize found = 0;
        for (const GameplayDebuggerCategoryType& type : types) {
            if (type.name == wanted.name) {
                ++found;
                CHECK(type.slot == wanted.slot);
                CHECK(type.enabledByDefault == wanted.enabledByDefault);
                CHECK(type.needsTarget == wanted.needsTarget);
            }
        }

        CHECK(found == 1);
    }
}

// 이동 중인 AI의 줄이다.
TEST(AiDebugger_DescribesAMovingAi) {
    WalkingAi walking;
    World& world = walking.fixture.Current();
    const MoveAgent& agent = walking.agent;
    DebuggerPanel panel("AI");
    panel.Collect(world, agent.pawn);
    const NameOf controller(world, agent.ai);
    const NameOf pawn(world, agent.pawn);
    CHECK(panel.Says(0, "Controller: {}", controller.View()));
    CHECK(panel.Says(1, "Pawn: {}", pawn.View()));
    // Character가 아니면 이동 모드의 줄이 없다.
    CHECK(panel.FindLine("Movement mode") == panel.LineCount());

    const auto test = world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { return value.ReachTest(); });
    const auto points = world.With<PathFollowingComponent>(
        agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { return value.Path()->points.Size(); });
    REQUIRE(test && test.Value().HasValue() && points);
    const PathFollowingReachTest reach = test.Value().Value();
    const usize path = panel.FindLine("Navmesh: ");
    CHECK(panel.Says(path,
                     "Navmesh: None, path following: Moving (1..2/{}), dot: {:.2f}, "
                     "distance: {:.2f}, height: {:.2f}",
                     static_cast<uint64>(points.Value()), reach.dot, reach.distance, reach.height));
    CHECK(reach.isTooFar && !reach.hasPassed);
    char distance[32];
    FixedStringBuilder distanceText(distance);
    distanceText.AppendFormat("{:.2f}", reach.distance);
    CHECK(panel.RunColor(path, distanceText.View()) == FailedColor);
    char dot[32];
    FixedStringBuilder dotText(dot);
    dotText.AppendFormat("{:.2f}", reach.dot);
    CHECK(panel.RunColor(path, dotText.View()) == Color::Yellow());

    const usize behavior = panel.FindLine("Behavior: ");
    REQUIRE(behavior < panel.LineCount());
    CHECK(panel.RunColor(behavior, "Running") == Color::Yellow());
    CHECK(panel.Says(behavior + 1, "Active task: Move"));
    CHECK(panel.Says(behavior + 2, "Gameplay tasks: 1"));
    const SharedPtr<GameplayTask> task = QueuedTask(world, agent);
    REQUIRE(task);
    SystemAllocator allocator;
    String resources(allocator);
    REQUIRE(task->RequiredResources().DescribeTo(resources));
    CHECK(!resources.IsEmpty());
    const NameOf owner(world, walking.brain);
    CHECK(panel.Says(behavior + 3, "  {} [Behavior] Active:{} owner: {} resources: {}",
                     task->DebugName(), static_cast<uint32>(task->Priority()), owner.View(),
                     resources.View()));
    CHECK(panel.RunColor(behavior + 3, "Active") == Color::Green());
    CHECK(panel.LineCount() == behavior + 4);

    char name[256];
    FixedStringBuilder overhead(name);
    overhead.AppendFormat("{} {}", controller.View(), pawn.View());
    CHECK(panel.HasLabel(world, agent.pawn, overhead.View(), Color::White()));
    // 경로는 켤 때만 그린다.
    CHECK(panel.report.Shapes().IsEmpty());
}

// 긴 이름의 task도 끝까지 보인다.
TEST(AiDebugger_ShowsALongTaskName) {
    // 줄이 값 하나를 바꾸는 자리(256바이트)보다 길다.
    constexpr usize NameBytes = 300;
    char longName[NameBytes];
    for (char& character : longName) {
        character = 'w';
    }

    const StringView name(longName, NameBytes);
    ai_bt_test::TreeEnv scene;
    const ObjectHandle tree = scene.Tree(1);
    const ObjectHandle root = scene.Node<BtSequence>(tree, "Root");
    const ObjectHandle wait = scene.Node<BtTaskWait>(tree, name);
    auto* const data = scene.Get<BtTaskWait>(wait);
    REQUIRE(scene.registered && data != nullptr);
    data->waitTime.defaultValue = 1000.0f;
    const ObjectHandle board = scene.Board(1);
    REQUIRE(scene.AddKey(board, "Key", BlackboardKeyKind::Int) && scene.SetBoard(tree, board));
    REQUIRE(scene.SetRoot(tree, root) && scene.AddChild(root, wait));
    const auto built = scene.Build(tree);
    MoveFixture fixture;
    REQUIRE(built && fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    REQUIRE(!RunMoveTree(world, agent, built.Value(), [](BlackboardComponent&) noexcept {
                 return Result<void>::Success();
             }).IsNull());
    fixture.Frames(1);
    DebuggerPanel panel("AI");
    panel.Collect(world, agent.pawn);
    CHECK(panel.Says(panel.FindLine("Active task: "), "Active task: {}", name));
}

// 멈춘 AI는 Paused이고, 멈춘 이동에는 도착 판정의 값이 없다.
TEST(AiDebugger_DescribesAPausedAi) {
    WalkingAi walking;
    World& world = walking.fixture.Current();
    CHECK(world.With<BehaviorTreeComponent>(
        walking.brain, [](BehaviorTreeComponent& tree) noexcept { tree.PauseLogic("test"); }));
    CHECK(world.With<PathFollowingComponent>(
        walking.agent.pathFollowing,
        [](PathFollowingComponent& value) noexcept { value.PauseMove(); }));
    REQUIRE(AgentStatus(world, walking.agent) == PathFollowingStatus::Paused);
    DebuggerPanel panel("AI");
    panel.Collect(world, walking.agent.pawn);
    CHECK(panel.Says(panel.FindLine("Navmesh: "), "Navmesh: None, path following: Paused"));
    CHECK(panel.RunColor(panel.FindLine("Behavior: "), "Paused") == Color::Yellow());
}

// AI가 조종하지 않는 Character다.
TEST(AiDebugger_DescribesACharacterWithoutAi) {
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const auto spawned = world.SpawnActor<Character>();
    REQUIRE(spawned);
    const auto movement = world.With<Character>(
        spawned.Value(), [](Character& value) noexcept { return value.CharacterMovementHandle(); });
    REQUIRE(movement);
    const auto setMode = [&](MovementMode mode, uint8 custom) noexcept {
        return world
            .With<CharacterMovementComponent>(movement.Value(),
                                              [&](CharacterMovementComponent& value) noexcept {
                                                  value.SetMovementMode(mode, custom);
                                              })
            .IsOk();
    };
    REQUIRE(setMode(MovementMode::Flying, 0));
    DebuggerPanel panel("AI");
    panel.Collect(world, spawned.Value());
    const NameOf pawn(world, spawned.Value());
    CHECK(panel.LineCount() == 3);
    CHECK(panel.Says(0, "Controller: none"));
    CHECK(panel.Says(1, "Pawn: {}", pawn.View()));
    CHECK(panel.Says(2, "Movement mode: Flying, base: none"));
    CHECK(panel.HasLabel(world, spawned.Value(), pawn.View(), Color::White()));

    REQUIRE(setMode(MovementMode::Custom, 3));
    panel.Collect(world, spawned.Value());
    CHECK(panel.Says(2, "Movement mode: Custom 3, base: none"));
}

// 머리 위의 표시다. 대상과 플레이어 자신의 Pawn은 뺀다.
TEST(AiDebugger_MarksPawns) {
    AiVariables variables;
    WalkingAi walking;
    World& world = walking.fixture.Current();
    const MoveAgent idle = SpawnMoveAgent(world, Vec3d(500.0, 0.0, 0.0));
    const auto spawnPawn = [&](double y) noexcept {
        const auto pawn = world.SpawnActor<MoveNodeTestPawn>(
            SpawnParams::At(Transform(Quatd::Identity(), Vec3d(700.0, y, 100.0), Vec3d::One())));
        return pawn ? pawn.Value() : ObjectHandle();
    };
    const ObjectHandle empty = spawnPawn(200.0);
    const ObjectHandle own = spawnPawn(400.0);
    const auto player = world.SpawnActor<PlayerController>();
    REQUIRE(!idle.pawn.IsNull() && !empty.IsNull() && !own.IsNull() && player);
    REQUIRE(world.With<PlayerController>(
        player.Value(), [&](PlayerController& value) noexcept { return value.Possess(own); }));

    // 대상이 없어도 표시한다.
    DebuggerPanel panel("AI");
    panel.Collect(world, ObjectHandle(), player.Value());
    CHECK(panel.LineCount() == 0);
    CHECK(panel.HasLabel(world, walking.agent.pawn, "AI", Color::Green()));
    CHECK(panel.HasLabel(world, idle.pawn, "AI", Color::Red()));
    CHECK(panel.HasLabel(world, empty, "Pawn", Color::Green()));
    CHECK(panel.LabelOver(world, own) == nullptr);

    // 대상에는 표시 대신 이름이 뜬다.
    panel.Collect(world, empty, player.Value());
    const NameOf name(world, empty);
    CHECK(panel.HasLabel(world, empty, name.View(), Color::White()));
    CHECK(panel.HasLabel(world, idle.pawn, "AI", Color::Red()));

    // Pawn이 아닌 대상이면 표시만 남는다.
    panel.Collect(world, idle.ai, player.Value());
    CHECK(panel.LineCount() == 0 && panel.HasLabel(world, empty, "Pawn", Color::Green()));

    REQUIRE(variables.Run("ai.debugger.draw_marks false"));
    panel.Collect(world, empty, player.Value());
    CHECK(panel.LabelOver(world, idle.pawn) == nullptr);
    CHECK(panel.HasLabel(world, empty, name.View(), Color::White()));
}

// 경로는 켰을 때만 그린다. 지난 점과 남은 점은 색이 다르다.
TEST(AiDebugger_DrawsThePath) {
    AiVariables variables;
    WalkingAi walking;
    World& world = walking.fixture.Current();
    REQUIRE(variables.Run("ai.debugger.draw_paths true"));
    DebuggerPanel panel("AI");
    panel.Collect(world, walking.agent.pawn);
    struct Drawn {
        usize points = 0;
        usize corridor = 0;
        Vec3d first;
        Vec3d last;
    };
    const auto drawn = world.With<PathFollowingComponent>(
        walking.agent.pathFollowing, [](PathFollowingComponent& value) noexcept {
            const NavPath& path = *value.Path();
            return Drawn{.points = path.points.Size(),
                         .corridor = path.corridor.Size(),
                         .first = path.points[0].location,
                         .last = path.points.Last().location};
        });
    REQUIRE(drawn);
    const Drawn& path = drawn.Value();
    const Vec3d raise(0.0, 0.0, PathHeight);
    REQUIRE(path.points >= 2 && path.corridor >= 1);
    REQUIRE(panel.CountShapes(Shape::Box) == path.points);
    const GameplayDebuggerShape& first = *panel.Shape(Shape::Box, 0);
    const GameplayDebuggerShape& last = *panel.Shape(Shape::Box, path.points - 1);
    CHECK(first.location == path.first + raise && first.color == PassedPathColor);
    CHECK(last.location == path.last + raise && last.color == PathColor);
    CHECK(first.extent == Vec3d(16.0, 16.0, 16.0));

    // 통로의 다각형은 비치는 면과 둘레의 선이다.
    REQUIRE(panel.CountShapes(Shape::Polygon) == path.corridor);
    usize edges = 0;
    for (usize index = 0; index < path.corridor; ++index) {
        const GameplayDebuggerShape& polygon = *panel.Shape(Shape::Polygon, index);
        CHECK(polygon.color.a == 90);
        edges += polygon.vertexCount;
    }

    CHECK(panel.CountShapes(Shape::Segment) == edges + path.points - 1);
    REQUIRE(variables.Run("ai.debugger.draw_paths false"));
    panel.Collect(world, walking.agent.pawn);
    CHECK(panel.report.Shapes().IsEmpty());
}

// 목표가 Actor이면 경로의 끝에서 그 자리까지 흰 선을 긋는다. 통로 없는 경로는 (direct)다.
TEST(AiDebugger_DrawsTheGoalActor) {
    AiVariables variables;
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, MoveStart);
    const ObjectHandle goal = SpawnMarker(world, MoveEnd);
    REQUIRE(!agent.ai.IsNull() && !goal.IsNull());
    const auto moved = world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        AiMoveRequest request = AiMoveRequest::ToActor(goal);
        request.usePathfinding = false;
        return value.MoveTo(request).code;
    });
    REQUIRE(moved && moved.Value() == PathFollowingRequestResultCode::RequestSuccessful);
    REQUIRE(variables.Run("ai.debugger.draw_paths true"));
    DebuggerPanel panel("AI");
    panel.Collect(world, agent.pawn);
    const usize line = panel.FindLine("Navmesh: ");
    REQUIRE(line < panel.LineCount());
    CHECK(panel.RunColor(line, " (direct)") == Color::Yellow());
    CHECK(panel.CountShapes(Shape::Polygon) == 0);
    const usize segments = panel.CountShapes(Shape::Segment);
    REQUIRE(segments == 2);
    const GameplayDebuggerShape& toGoal = *panel.Shape(Shape::Segment, segments - 1);
    CHECK(toGoal.color == Color::White());
    CHECK(toGoal.extent == MoveEnd + Vec3d(0.0, 0.0, PathHeight));
    // brain이 없으면 판단의 줄이 없다.
    CHECK(panel.FindLine("Behavior") == panel.LineCount());
}

// 왼쪽 단은 판단의 설명, 오른쪽 단은 blackboard다.
TEST(AiDebugger_ShowsTheBehaviorTree) {
    BlackboardAi ai(2);
    World& world = ai.fixture.Current();
    DebuggerPanel panel("BehaviorTree");
    panel.Collect(world, ai.agent.pawn);
    const NameOf brain(world, ai.brain);
    CHECK(panel.Says(0, "Brain: {}", brain.View()));
    CHECK(panel.FindLine("Behavior tree: ") == 1);
    CHECK(panel.FindLine("  0. Root [BtSequence]") == 2);
    CHECK(panel.FindLine("  1. Work [TestTask]") == 3);
    CHECK(panel.Says(4, "[Shift+PageUp] and [Shift+PageDown] scroll the blackboard"));
    CHECK(panel.FindLine("Blackboard (asset: ") == 5);
    CHECK(panel.Says(6, "  Key00: 0"));
    CHECK(panel.Says(7, "  Key01: 10"));
    CHECK(panel.LineCount() == 8);
    CHECK(panel.RunColor(7, "  Key01") == Color::White());
    CHECK(panel.RunColor(7, " 10") == Color::Yellow());
    const DebugTextBatch& texts = panel.report.Texts();
    REQUIRE(texts.Columns().Size() == 2);
    CHECK(texts.Columns()[1].x == 600.0f);
    CHECK(texts.Lines()[3].column == 0 && texts.Lines()[4].column == 1);
    CHECK(texts.Lines()[7].column == 1);
}

// 다섯 줄씩 움직이고 양 끝에서 멈춘다. 첫 줄은 늘 남는다.
TEST(AiDebugger_ScrollsTheBlackboard) {
    constexpr uint32 KeyCount = 12;
    constexpr usize Up = 0;
    constexpr usize Down = 1;
    constexpr usize FirstKeyLine = 6;
    BlackboardAi ai(KeyCount);
    World& world = ai.fixture.Current();
    DebuggerPanel panel("BehaviorTree");
    const auto shows = [&](StringView firstKey, usize keys) noexcept {
        panel.Collect(world, ai.agent.pawn);
        return panel.FindLine("Blackboard (asset: ") == FirstKeyLine - 1 &&
               panel.FindLine("  Key") == FirstKeyLine &&
               panel.FindLine(firstKey) == FirstKeyLine && panel.LineCount() == FirstKeyLine + keys;
    };
    CHECK(shows("  Key00", 12));
    panel.Press(world, ai.agent.pawn, Up);
    CHECK(shows("  Key00", 12));
    panel.Press(world, ai.agent.pawn, Down);
    CHECK(shows("  Key05", 7));
    panel.Press(world, ai.agent.pawn, Down);
    CHECK(shows("  Key10", 2));
    panel.Press(world, ai.agent.pawn, Down);
    CHECK(shows("  Key11", 1));
    panel.Press(world, ai.agent.pawn, Up);
    CHECK(shows("  Key06", 6));
    panel.category->OnTargetChanged();
    CHECK(shows("  Key00", 12));
}

// brain이 없는 대상이다. blackboard가 없으면 오른쪽 단도 없다.
TEST(AiDebugger_ShowsMissingParts) {
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    REQUIRE(!agent.pawn.IsNull());
    DebuggerPanel panel("BehaviorTree");
    panel.Collect(world, agent.pawn);
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Brain: none"));
    panel.Collect(world, agent.ai);
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Brain: none"));

    // 트리를 돌리지 않는 brain은 이름만 나온다.
    const auto brain = world.AddComponent<BehaviorTreeComponent>(agent.ai);
    REQUIRE(brain);
    REQUIRE(world.With<AiController>(
        agent.ai, [&](AiController& value) noexcept { return value.SetBrain(brain.Value()); }));
    panel.Collect(world, agent.pawn);
    const NameOf name(world, brain.Value());
    CHECK(panel.LineCount() == 1 && panel.Says(0, "Brain: {}", name.View()));
}

// AiController의 brain이 없으면 대상에 붙은 brain을 본다.
TEST(AiDebugger_ShowsTheBrainOfTheTarget) {
    MoveFixture fixture;
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    const MoveAgent agent = SpawnMoveAgent(world, Vec3d());
    REQUIRE(!agent.pawn.IsNull());
    const auto own = world.AddComponent<BehaviorTreeComponent>(agent.pawn);
    REQUIRE(own);
    DebuggerPanel panel("BehaviorTree");
    panel.Collect(world, agent.pawn);
    const NameOf ownName(world, own.Value());
    CHECK(panel.Says(0, "Brain: {}", ownName.View()));

    const auto controlling = world.AddComponent<BehaviorTreeComponent>(agent.ai);
    REQUIRE(controlling);
    REQUIRE(world.With<AiController>(agent.ai, [&](AiController& value) noexcept {
        return value.SetBrain(controlling.Value());
    }));
    panel.Collect(world, agent.pawn);
    const NameOf controllingName(world, controlling.Value());
    CHECK(panel.Says(0, "Brain: {}", controllingName.View()));
}

} // namespace rocks::test::ai_bt_run::bt_move_test::ai_debugger_category_tests_file
