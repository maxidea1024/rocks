#include "AiDebuggerCategory.h"

#include "DebuggerObjects.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Config/CVar.h>
#include <Core/Text/StringBuilder.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <GameplayDebugger/GameplayDebuggerContext.h>
#include <GameplayDebugger/GameplayDebuggerReport.h>
#include <GameplayTasks/GameplayTask.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/ObjectName.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace rocks::detail {

namespace {

constinit CVar<bool> DrawMarksVar =
    cvar::Var("ai.debugger.draw_marks", true)
        .Help("Marks every pawn above its head while the AI debugger category is on.");

constinit CVar<bool> DrawPathsVar =
    cvar::Var("ai.debugger.draw_paths", false)
        .Help("Draws the path of the debugged pawn while the AI debugger category is on.");

constexpr usize LabelBytes = 512;
constexpr Color FailedColor(255, 165, 0);
constexpr Color PassedPathColor(100, 100, 100);
constexpr Color PathColor(192, 192, 192);
// 통로의 다각형은 비쳐 보인다(UE DrawAlpha).
constexpr uint8 CorridorAlpha = 90;
// 경로를 바닥에서 띄우는 거리와 점 상자의 반 크기다(UE NavigationDebugDrawing).
constexpr Vec3d PathOffset(0.0, 0.0, 15.0);
constexpr Vec3d PathPointExtent(16.0, 16.0, 16.0);
constexpr usize MinPolygonVertices = 3;

StringView MovementModeText(MovementMode mode) noexcept {
    switch (mode) {
    case MovementMode::None:
        return "None";
    case MovementMode::Walking:
        return "Walking";
    case MovementMode::NavWalking:
        return "NavWalking";
    case MovementMode::Falling:
        return "Falling";
    case MovementMode::Swimming:
        return "Swimming";
    case MovementMode::Flying:
        return "Flying";
    case MovementMode::Custom:
        return "Custom";
    }

    return "Unknown";
}

StringView PathStatusText(PathFollowingStatus status) noexcept {
    switch (status) {
    case PathFollowingStatus::Idle:
        return "Idle";
    case PathFollowingStatus::Paused:
        return "Paused";
    case PathFollowingStatus::Moving:
        return "Moving";
    }

    return "Unknown";
}

// 충돌 원기둥의 꼭대기다.
Vec3d HeadLocation(const Actor& actor) noexcept {
    double radius = 0.0;
    double halfHeight = 0.0;
    actor.SimpleCollisionCylinder(radius, halfHeight);
    return actor.ActorLocation() + Vec3d(0.0, 0.0, halfHeight);
}

void AddOverheadName(World& world, ObjectHandle pawn, ObjectHandle controller,
                     GameplayDebuggerReport& out) noexcept {
    char buffer[LabelBytes];
    FixedStringBuilder text(buffer);
    if (!controller.IsNull()) {
        AppendObjectName(world, controller, text);
        text.Append(" ");
    }

    AppendObjectName(world, pawn, text);
    (void)world.With<Pawn>(pawn, [&](Pawn& value) noexcept {
        out.AddLabelAbove(HeadLocation(value), text.View(), Color::White());
    });
}

// 플레이어의 Pawn과 대상을 뺀 Pawn마다 머리 위에 표시한다(UE DrawPawnIcons).
void AddMarks(const GameplayDebuggerContext& context, GameplayDebuggerReport& out) noexcept {
    World& world = context.world;
    const auto own = world.With<PlayerController>(
        context.player, [](PlayerController& player) noexcept { return player.PawnHandle(); });
    const ObjectHandle ownPawn = own ? own.Value() : ObjectHandle();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (actor == ownPawn || actor == context.target || world.IsDestroyRequested(actor)) {
            return;
        }

        const auto head =
            world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return HeadLocation(pawn); });
        if (!head) {
            return;
        }

        const ObjectHandle controller = AiControllerOf(world, actor);
        if (controller.IsNull()) {
            out.AddLabelAbove(head.Value(), "Pawn", Color::Green());
            return;
        }

        const auto brain = world.With<AiController>(
            controller, [](AiController& value) noexcept { return value.Brain(); });
        const auto running = world.With<BrainComponent>(
            brain ? brain.Value() : ObjectHandle(),
            [](BrainComponent& value) noexcept { return value.IsRunning(); });
        out.AddLabelAbove(head.Value(), "AI",
                          running && running.Value() ? Color::Green() : Color::Red());
    });
}

void AddMovement(World& world, ObjectHandle pawn, GameplayDebuggerReport& out) noexcept {
    const auto handle = world.With<Character>(
        pawn, [](Character& value) noexcept { return value.CharacterMovementHandle(); });
    if (!handle) {
        return;
    }

    ObjectHandle base;
    GameplayDebuggerLine line = out.Line();
    const auto described = world.With<CharacterMovementComponent>(
        handle.Value(), [&](CharacterMovementComponent& movement) noexcept {
            line.Text("Movement mode: ").Value(MovementModeText(movement.GetMovementMode()));
            if (movement.GetMovementMode() == MovementMode::Custom) {
                line.Value(" ").Value(static_cast<uint32>(movement.CustomMovementMode()));
            }

            base = movement.MovementBase();
        });
    if (!described) {
        line.Text("Movement mode: ").Value("no movement component");
        return;
    }

    line.Text(", base: ");
    if (base.IsNull()) {
        line.Value("none");
        return;
    }

    const auto owner = world.With<Component>(
        base, [](Component& component) noexcept { return component.GetOwner(); });
    AddObjectName(world, owner ? owner.Value() : ObjectHandle(), line);
    line.Value(".");
    AddObjectName(world, base, line);
}

void AddReachValue(StringView name, double value, bool isFailed,
                   GameplayDebuggerLine& line) noexcept {
    line.Text(name).Colored(isFailed ? FailedColor : Color::Yellow(), value);
}

void AddPathFollowing(World& world, const PathFollowingComponent& following,
                      GameplayDebuggerReport& out) noexcept {
    GameplayDebuggerLine line = out.Line();
    line.Text("Navmesh: ");
    NavigationSystem* const navigation = world.GetNavigationSystem();
    if (navigation == nullptr) {
        line.Value("none");
    } else {
        AddName(world, navigation->AgentNameFor(following.AgentProperties()), line);
    }

    line.Text(", path following: ").Value(PathStatusText(following.Status()));
    if (following.Status() != PathFollowingStatus::Moving) {
        return;
    }

    if (!following.HasValidPath()) {
        line.Value(" (invalid path)");
    } else if (following.HasDirectPath()) {
        line.Value(" (direct)");
    } else {
        line.Value(" (").Value(following.CurrentPathIndex() + 1).Value("..");
        line.Value(following.NextPathIndex() + 1).Value("/");
        line.Value(static_cast<uint64>(following.Path()->points.Size())).Value(")");
    }

    if (!following.CurrentCustomLink().IsNull()) {
        line.Value(" (custom link)");
    }

    const Optional<PathFollowingReachTest> test = following.ReachTest();
    if (test.HasValue()) {
        AddReachValue(", dot: ", test.Value().dot, !test.Value().hasPassed, line);
        AddReachValue(", distance: ", test.Value().distance, test.Value().isTooFar, line);
        AddReachValue(", height: ", test.Value().height, test.Value().isHeightTooFar, line);
    }
}

void AddTask(World& world, const GameplayTask& task, String& text,
             GameplayDebuggerReport& out) noexcept {
    GameplayDebuggerLine line = out.Line();
    line.Text("  ").Text(task.DebugName());
    if (!task.InstanceName().IsNone()) {
        line.Value(" [");
        AddName(world, task.InstanceName(), line);
        line.Value("]");
    }

    const Color color = task.State() == GameplayTaskState::Active ? Color::Green() : FailedColor;
    line.Text(" ").Colored(color, GameplayTaskStateName(task.State()));
    line.Colored(color, ":").Colored(color, static_cast<uint32>(task.Priority()));
    line.Text(" owner: ");
    AddObjectName(world, task.Owner(), line);
    text.Clear();
    // 글이 모자라면 자원의 번호 일부만 빠진다.
    (void)task.RequiredResources().DescribeTo(text);
    line.Text(" resources: ").Value(text);
}

void AddAnimation(World& world, ObjectHandle pawn, GameplayDebuggerReport& out) noexcept {
    const ObjectHandle mesh = world.FindComponent<SkeletalMeshComponent>(pawn);
    (void)world.With<SkeletalMeshComponent>(mesh, [&](SkeletalMeshComponent& value) noexcept {
        const Optional<AnimationCompositionStatus> playing =
            value.FindAnimationComposition(value.ActiveAnimationComposition(Name()));
        if (!playing.HasValue()) {
            return;
        }

        const AnimationCompositionStatus& status = playing.Value();
        GameplayDebuggerLine line = out.Line();
        line.Text("Animation composition: ").Value(status.asset);
        if (status.loading) {
            line.Value(" (loading)");
            return;
        }

        line.Text(", section: ");
        AddName(world, status.section, line);
        line.Text(", at: ").Value(status.position).Value("s");
        if (status.paused) {
            line.Value(" (paused)");
        }
    });
}

} // namespace

AiDebuggerCategory::AiDebuggerCategory(Allocator& allocator) noexcept
    : text_(allocator), vertices_(allocator) {
}

void AiDebuggerCategory::Collect(const GameplayDebuggerContext& context,
                                 GameplayDebuggerReport& out) noexcept {
    World& world = context.world;
    if (DrawMarksVar.GetOrDefault()) {
        AddMarks(context, out);
    }

    const ObjectHandle pawn = context.target;
    if (!world.With<Pawn>(pawn, [](Pawn&) noexcept {})) {
        return;
    }

    const ObjectHandle controller = AiControllerOf(world, pawn);
    AddOverheadName(world, pawn, controller, out);
    GameplayDebuggerLine controllerLine = out.Line();
    controllerLine.Text("Controller: ");
    AddObjectName(world, controller, controllerLine);
    GameplayDebuggerLine pawnLine = out.Line();
    pawnLine.Text("Pawn: ");
    AddObjectName(world, pawn, pawnLine);
    AddMovement(world, pawn, out);

    ObjectHandle following;
    ObjectHandle brain;
    ObjectHandle tasks;
    (void)world.With<AiController>(controller, [&](AiController& value) noexcept {
        following = value.PathFollowingHandle();
        brain = value.Brain();
        tasks = value.TasksComponent();
    });
    (void)world.With<PathFollowingComponent>(following,
                                             [&](PathFollowingComponent& value) noexcept {
                                                 AddPathFollowing(world, value, out);
                                                 if (DrawPathsVar.GetOrDefault()) {
                                                     DrawPath(world, value, out);
                                                 }
                                             });
    AddBrain(world, brain, out);
    AddTasks(world, tasks, out);
    AddAnimation(world, pawn, out);
}

void AiDebuggerCategory::AddBrain(World& world, ObjectHandle brain,
                                  GameplayDebuggerReport& out) noexcept {
    const auto state = world.With<BrainComponent>(brain, [](BrainComponent& value) noexcept {
        return value.IsRunning()  ? StringView("Running")
               : value.IsPaused() ? StringView("Paused")
                                  : StringView("Inactive");
    });
    if (!state) {
        return;
    }

    GameplayDebuggerLine line = out.Line();
    line.Text("Behavior: ").Value(state.Value());
    // behavior tree가 아닌 brain이면 상태만 보인다.
    (void)world.With<BehaviorTreeComponent>(brain, [&](BehaviorTreeComponent& tree) noexcept {
        // 메모리가 모자라면 글의 뒤만 빠진다.
        text_.Clear();
        (void)tree.DescribeActiveTrees(text_);
        line.Text(", tree: ").Value(text_);
        text_.Clear();
        (void)tree.DescribeActiveTasks(text_);
        out.Line().Text("Active task: ").Value(text_);
    });
}

void AiDebuggerCategory::AddTasks(World& world, ObjectHandle tasks,
                                  GameplayDebuggerReport& out) noexcept {
    (void)world.With<GameplayTasksComponent>(tasks, [&](GameplayTasksComponent& value) noexcept {
        const Span<const SharedPtr<GameplayTask>> ticking = value.TickingTasks();
        if (!ticking.IsEmpty()) {
            out.Line().Text("Ticking tasks: ").Value(static_cast<uint64>(ticking.Size()));
        }

        for (const SharedPtr<GameplayTask>& task : ticking) {
            AddTask(world, *task, text_, out);
        }

        const Span<const SharedPtr<GameplayTask>> queue = value.PriorityQueue();
        out.Line().Text("Gameplay tasks: ").Value(static_cast<uint64>(queue.Size()));
        for (const SharedPtr<GameplayTask>& task : queue) {
            AddTask(world, *task, text_, out);
        }
    });
}

void AiDebuggerCategory::DrawPath(World& world, const PathFollowingComponent& following,
                                  GameplayDebuggerReport& out) noexcept {
    const NavPath* const path = following.Path();
    if (path == nullptr) {
        return;
    }

    NavigationSystem* const navigation = world.GetNavigationSystem();
    for (const NavPolyRef poly : path->corridor) {
        // 그 사이 다시 지은 navmesh에 없는 다각형은 건너뛴다.
        const auto color = navigation != nullptr
                               ? navigation->PolyOutline(path->agentIndex, poly, vertices_)
                               : Result<Color>::Failure(ErrorCode::NotReady);
        if (!color) {
            continue;
        }

        for (Vec3d& vertex : vertices_) {
            vertex += PathOffset;
        }

        const usize count = vertices_.Size();
        if (count >= MinPolygonVertices) {
            Color fill = color.Value();
            fill.a = CorridorAlpha;
            out.AddPolygon(vertices_.View(), fill);
        }

        for (usize index = 0; index < count; ++index) {
            out.AddSegment(vertices_[index], vertices_[(index + 1) % count], color.Value());
        }
    }

    const int64 next = following.NextPathIndex();
    for (usize index = 0; index < path->points.Size(); ++index) {
        const Color color = static_cast<int64>(index) < next ? PassedPathColor : PathColor;
        const Vec3d point = path->points[index].location + PathOffset;
        out.AddBox(point, PathPointExtent, Quatd::Identity(), color);
        if (index > 0) {
            out.AddSegment(path->points[index - 1].location + PathOffset, point, color);
        }
    }

    const auto goal = world.With<Actor>(
        following.MoveGoal(), [](Actor& actor) noexcept { return actor.ActorLocation(); });
    if (goal && !path->points.IsEmpty()) {
        out.AddSegment(path->points.Last().location + PathOffset, goal.Value() + PathOffset,
                       Color::White());
    }
}

} // namespace rocks::detail
