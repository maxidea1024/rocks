#include "StateTreeTaskTestSupport.h"

#include <Ai/Tests/BtMoveTestSupport.h>
#include <Base/InitializerList.h>
#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTask.generated.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTask.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTaskInstanceData.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>

// 이동 task의 시험이다(Docs/Design/StateTree 12.8절, SR6d). navmesh는 평평한 바닥이고 물리가 없어
// Floating 이동은 받은 속도로 움직인다.
namespace rocks::test {

namespace state_tree_move_to_task_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using namespace ai_bt_run::bt_move_test;
using MoveData = StateTreeMoveToTaskInstanceData;

const Vec3d Start(-300.0, MoveLineY, 0.0);
const Vec3d Goal(300.0, MoveLineY, 0.0);
const Vec3d OtherGoal(-300.0, -MoveLineY, 0.0);
constexpr float CustomRadius = 25.0f;

constexpr const char* MovedInfo =
    "State Tree ({Asset}) node ({Node}) destination has moved; moving again";
constexpr const char* GoneError =
    "State Tree ({Asset}) node ({Node}) can't move to an actor that is gone";

struct MoveTree : TaskTree<StateTreeMoveToTask> {
    MoveTree() noexcept : TaskTree(GeneratedType<StateTreeAiComponentSchema>::Id()) {
        auto* const probe = Get<ProbeTask>(Task(root, "Writer"));
        ready = ready && probe != nullptr;
        if (probe != nullptr) {
            probe->callback = &writer;
        }
    }

    bool FeedGoal(const Vec3d& goal) noexcept {
        return FeedInput<MoveData>(*this, task->id, "destination", goal);
    }

    // targetActor를 전역 매개변수에 잇는다. 시작할 때 target으로 바꾼다.
    bool FeedTarget(ObjectHandle target) noexcept {
        PropertyBag empty;
        if (!MakeActorBag(*this, {}, empty) || !MakeActorBag(*this, target, next)) {
            return false;
        }

        writer.next = &next;
        return FeedBag<MoveData>(*this, task->id, "targetActor", Move(empty));
    }

    // destination과 targetActor를 전역 매개변수 둘에 함께 잇는다.
    bool FeedGoalAndTarget() noexcept {
        const BagMember members[] = {
            InputMember<Vec3d>(),
            {"Target", PropertyBagPropertyType::Object, GeneratedType<Actor>::Id()}};
        PropertyBag bag;
        return MakeBag(scene.registry.Types(), scene.env.allocator, members, bag) &&
               FeedBag<MoveData>(*this, task->id, "destination", Move(bag)) &&
               state_tree_parameter_test::Link(
                   *this, Get<StateTree>(tree)->parametersId,
                   state_tree_binding_test::Segment(state_tree_parameter_test::BagField(1)),
                   task->id, FieldSegment<MoveData>(*this, "targetActor"));
    }

    // 도는 동안 destination을 goal로 바꾼다(다음 Tick).
    bool MoveGoal(const Vec3d& goal) noexcept {
        const BagMember members[] = {InputMember<Vec3d>()};
        next = PropertyBag();
        writer.next = &next;
        return MakeBag(scene.registry.Types(), scene.env.allocator, members, next) &&
               SetInput(scene.env.allocator, next, goal);
    }

    // task가 Tick을 바라는지다. 만들지 못하면 시험 실패다.
    bool Ticks() noexcept {
        const SharedPtr<const StateTreeTemplate> templ = Build();
        CHECK(templ.Get() != nullptr);
        return templ.Get() != nullptr && static_cast<const StateTreeRuntimeTask&>(
                                             state_tree_binding_test::NodeOf(*templ, task->id))
                                             .ShouldCallTick();
    }

    ParameterWriter writer;
    PropertyBag next;
};

// 바닥 위의 AI 하나가 tree를 돌리는 장면이다. tree가 이것보다 오래 산다.
struct MoveScene {
    bool Open(const Vec3d& at = Start) noexcept {
        if (!fixture.engine && (!fixture.Start() || !BuildMoveFloor(fixture.Current()))) {
            return false;
        }

        agent = SpawnMoveAgent(fixture.Current(), at);
        return !agent.tasks.IsNull();
    }

    bool Run(MoveTree& tree) noexcept {
        brain = AttachTree<StateTreeAiComponent>(fixture.Current(), agent.ai, tree.Build());
        return !brain.IsNull();
    }

    bool Reaches(StringView state, int limit = MoveFrameLimit) noexcept {
        return fixture.RunUntil([&]() noexcept { return StateIs(fixture.Current(), brain, state); },
                                limit);
    }

    bool IsNear(const Vec3d& at) noexcept {
        return MoveDistance2D(AgentFeet(fixture.Current(), agent), at) < MoveAgentRadius * 2.0;
    }

    MoveFixture fixture;
    MoveAgent agent;
    ObjectHandle brain;
};

} // namespace

TEST(StateTreeMoveToTask_Location) {
    MoveTree tree;
    REQUIRE(tree.ready && tree.FeedGoal(Goal));
    MoveScene scene;
    REQUIRE(scene.Open() && scene.Run(tree));
    World& world = scene.fixture.Current();
    scene.fixture.Frames(MoveStartFrames);
    CHECK(StateIs(world, scene.brain, "Act"));
    SharedPtr<GameplayTask> queued = QueuedTask(world, scene.agent);
    REQUIRE(queued);
    CHECK(queued->Priority() == AiTaskPriority::High && !queued->Owner().IsNull());
    CHECK(static_cast<AiTaskMoveTo&>(*queued).MoveRequest().usePathfinding);
    CHECK(AgentStatus(world, scene.agent) == PathFollowingStatus::Moving);
    queued.Reset();
    CHECK(scene.Reaches("Done") && scene.IsNear(Goal));
    CHECK(QueueSize(world, scene.agent) == 0);

    // 이미 도착했으면 바로 성공한다.
    REQUIRE(scene.Open(Goal) && scene.Run(tree));
    CHECK(scene.Reaches("Done", MoveStartFrames));
    CHECK(QueueSize(world, scene.agent) == 0);
}

// navmesh 밖의 목표는 실패한다.
TEST(StateTreeMoveToTask_Unreachable) {
    MoveTree tree;
    REQUIRE(tree.ready && tree.FeedGoal(Vec3d(Goal.x, Goal.y, MoveOffNavmeshHeight)));
    MoveScene scene;
    REQUIRE(scene.Open() && scene.Run(tree));
    CHECK(scene.Reaches("Failed", MoveStartFrames));
    CHECK(AgentStatus(scene.fixture.Current(), scene.agent) == PathFollowingStatus::Idle);
}

TEST(StateTreeMoveToTask_Actor) {
    for (const bool tracking : {true, false}) {
        MoveTree tree;
        REQUIRE(tree.ready);
        tree.task->instance.trackMovingGoal = tracking;
        MoveScene scene;
        REQUIRE(scene.Open());
        World& world = scene.fixture.Current();
        const ObjectHandle marker = SpawnMarker(world, Goal);
        REQUIRE(tree.FeedTarget(marker) && scene.Run(tree));
        scene.fixture.Frames(MoveStartFrames);
        SharedPtr<GameplayTask> queued = QueuedTask(world, scene.agent);
        REQUIRE(queued);
        const AiMoveRequest& request = static_cast<AiTaskMoveTo&>(*queued).MoveRequest();
        CHECK(request.goalActor == (tracking ? marker : ObjectHandle{}));
        CHECK(request.goalLocation.HasValue() != tracking);
        queued.Reset();
        CHECK(scene.Reaches("Done") && scene.IsNear(Goal));
    }
}

// 없어진 Actor로 가라고 하면 destination으로 가지 않고 실패한다.
TEST(StateTreeMoveToTask_ActorIsGone) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    MoveTree tree;
    REQUIRE(tree.ready);
    MoveScene scene;
    REQUIRE(scene.Open());
    World& world = scene.fixture.Current();
    const ObjectHandle marker = SpawnMarker(world, Goal);
    REQUIRE(tree.FeedTarget(marker) && world.DestroyActor(marker) && scene.Run(tree));
    CHECK(scene.Reaches("Failed", MoveStartFrames));
    CHECK(logs.Count(LogLevel::Error, GoneError) == 1);
}

// 상태를 나가면 이동도 멈춘다.
TEST(StateTreeMoveToTask_ExitStopsTheMove) {
    MoveTree tree;
    REQUIRE(tree.ready && tree.FeedGoal(Goal));
    MoveScene scene;
    REQUIRE(scene.Open() && scene.Run(tree));
    World& world = scene.fixture.Current();
    scene.fixture.Frames(MoveStartFrames);
    REQUIRE(QueueSize(world, scene.agent) == 1);
    CHECK(world.With<StateTreeComponent>(
        scene.brain, [](StateTreeComponent& value) noexcept { value.StopLogic("test"); }));
    CHECK(QueueSize(world, scene.agent) == 0);
    scene.fixture.Frames(1);
    CHECK(AgentStatus(world, scene.agent) == PathFollowingStatus::Idle);
}

// 묶은 destination이 허용 오차보다 많이 바뀌면 다시 움직인다. 밀려 멈춘 동안은 기다린다.
TEST(StateTreeMoveToTask_DestinationMoves) {
    state_tree_test::TreeLogs logs(LogLevel::Info);
    LogInstallScope installed(logs.logs);
    MoveTree tree;
    REQUIRE(tree.ready && tree.FeedGoal(Goal));
    tree.task->instance.destinationMoveTolerance = MoveAgentRadius;
    MoveScene scene;
    REQUIRE(scene.Open() && scene.Run(tree));
    World& world = scene.fixture.Current();
    scene.fixture.Frames(MoveStartFrames);
    REQUIRE(tree.MoveGoal(Goal + Vec3d(MoveSmallShift, 0.0, 0.0)));
    scene.fixture.Frames(MoveStartFrames);
    CHECK(tree.writer.next == nullptr && logs.Count(LogLevel::Info, MovedInfo) == 0);

    auto claimed = GameplayTaskClaimResource::ClaimResource(
        world, scene.agent.tasks, AiResourceMovement, AiTaskPriority::Ultimate, Name());
    REQUIRE(claimed);
    claimed.Value()->ReadyForActivation();
    REQUIRE(tree.MoveGoal(OtherGoal));
    scene.fixture.Frames(MoveStartFrames);
    CHECK(tree.writer.next == nullptr && logs.Count(LogLevel::Info, MovedInfo) == 0);
    CHECK(StateIs(world, scene.brain, "Act"));
    claimed.Value()->ExternalCancel();
    scene.fixture.Frames(MoveStartFrames);
    CHECK(logs.Count(LogLevel::Info, MovedInfo) == 1);
    CHECK(scene.Reaches("Done") && scene.IsNear(OtherGoal));
}

// 유지 전환으로 다시 들어가면 앞 이동은 취소하고 새 이동으로만 끝난다.
TEST(StateTreeMoveToTask_Reenters) {
    MoveTree tree;
    REQUIRE(tree.ready && tree.FeedGoal(Goal) && tree.ReenterOnEvent());
    MoveScene scene;
    REQUIRE(scene.Open() && scene.Run(tree));
    World& world = scene.fixture.Current();
    scene.fixture.Frames(MoveStartFrames);
    SharedPtr<GameplayTask> first = QueuedTask(world, scene.agent);
    REQUIRE(first && SendReenter(world, scene.fixture.allocator, scene.brain));
    scene.fixture.Frames(MoveStartFrames);
    CHECK(StateIs(world, scene.brain, "Act") && first->IsFinished());
    CHECK(QueueSize(world, scene.agent) == 1);
    SharedPtr<GameplayTask> second = QueuedTask(world, scene.agent);
    CHECK(second && second.Get() != first.Get());
    first.Reset();
    second.Reset();
    CHECK(scene.Reaches("Done") && scene.IsNear(Goal));
}

// destination이 바뀔 수 있을 때만 Tick한다.
TEST(StateTreeMoveToTask_TicksOnlyForAMovingDestination) {
    MoveTree fixed;
    REQUIRE(fixed.ready);
    CHECK(!fixed.Ticks());

    MoveTree moving;
    REQUIRE(moving.ready && moving.FeedGoal(Goal));
    CHECK(moving.Ticks());
    moving.task->instance.targetActor = WeakObjectRef<Actor>(moving.tree);
    CHECK(!moving.Ticks());
    moving.task->instance.targetActor = {};
    moving.task->instance.trackMovingGoal = false;
    CHECK(!moving.Ticks());

    // 꺼진 trackMovingGoal도 묶이면 켜질 수 있다.
    MoveTree tracking;
    const BagMember flag[] = {InputMember<Vec3d>(), {"Track", PropertyBagPropertyType::Bool}};
    PropertyBag bag;
    REQUIRE(tracking.ready &&
            MakeBag(tracking.scene.registry.Types(), tracking.scene.env.allocator, flag, bag) &&
            FeedBag<MoveData>(tracking, tracking.task->id, "destination", Move(bag)));
    tracking.task->instance.trackMovingGoal = false;
    CHECK(!tracking.Ticks());
    REQUIRE(state_tree_parameter_test::Link(
        tracking, tracking.Get<StateTree>(tracking.tree)->parametersId,
        state_tree_binding_test::Segment(state_tree_parameter_test::BagField(1)), tracking.task->id,
        FieldSegment<MoveData>(tracking, "trackMovingGoal")));
    CHECK(tracking.Ticks());

    MoveTree actor;
    REQUIRE(actor.ready && actor.FeedGoalAndTarget());
    CHECK(!actor.Ticks());
}

TEST(StateTreeMoveToTask_AppliesAiSettings) {
    MoveTree tree;
    REQUIRE(tree.ready);
    AiSettings settings;
    settings.acceptanceRadius = CustomRadius;
    settings.allowStrafing = true;
    settings.acceptPartialPaths = false;
    settings.finishMoveOnGoalOverlap = false;
    tree.task->ApplyAiSettings(settings);
    const MoveData& data = tree.task->instance;
    CHECK(data.acceptableRadius == CustomRadius && data.allowStrafe && !data.allowPartialPath);
    CHECK(!data.reachTestIncludesAgentRadius && !data.reachTestIncludesGoalRadius);
}

// interface 형식으로도 컴포넌트를 찾는다.
TEST(StateTreeMoveToTask_FindsTheTaskOwner) {
    MoveScene scene;
    REQUIRE(scene.Open());
    World& world = scene.fixture.Current();
    const TypeId owner = GeneratedType<IGameplayTaskOwner>::Id();
    CHECK(world.FindComponent(scene.agent.pawn, owner) == scene.agent.tasks);
    CHECK(world.FindComponent(SpawnMarker(world, Goal), owner).IsNull());
}

} // namespace state_tree_move_to_task_tests_file

} // namespace rocks::test
