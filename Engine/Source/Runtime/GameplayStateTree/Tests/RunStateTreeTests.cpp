#include "StateTreeComponentAssetTestSupport.h"
#include "StateTreeComponentTestSupport.h"

#include <GameplayStateTree/RunStateTree.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>

// Actor에서 tree 돌리기의 시험이다(Docs/Design/StateTree 13.8·13.10절, SR7c).
namespace rocks::test {

namespace run_state_tree_tests_file {

namespace {

using namespace gameplay_state_tree_test;

// actor에서 id를 돌리고 그 컴포넌트를 scene.brain에 둔다.
bool Run(AssetBrainScene& scene, ObjectHandle actor, uint64 id) noexcept {
    StateTreeSoftReference reference(scene.world.allocator);
    if (!scene.Refer(id, reference)) {
        return false;
    }

    auto made = RunStateTree(scene.world.Current(), actor, reference);
    scene.brain = made ? made.Value() : ObjectHandle{};
    return made.IsOk();
}

ObjectHandle BrainOf(AssetBrainScene& scene, ObjectHandle controller) noexcept {
    auto brain = scene.world.Current().With<AiController>(
        controller, [](AiController& value) noexcept { return value.Brain(); });
    return brain ? brain.Value() : ObjectHandle{};
}

} // namespace

// 컴포넌트가 없으면 더해 바로 돌리고, 있으면 그것의 tree를 바꾼다.
TEST(RunStateTree_AddsAndReuses) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    auto spawned = scene.world.Current().SpawnActor<Actor>();
    REQUIRE(spawned && scene.Settle());
    const ObjectHandle actor = spawned.Value();
    REQUIRE(scene.world.Playing(actor));
    REQUIRE(Run(scene, actor, GuardTree));
    const ObjectHandle component = scene.brain;
    CHECK(scene.Pending() && !scene.Running());
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Root.Low"));

    // 도는 것을 멈추고 새 에셋을 처음부터 돌린다.
    REQUIRE(Run(scene, actor, ArcherTree));
    CHECK(scene.brain == component && !scene.Running());
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));

    // 시작하지 않은 Actor면 시작할 때 돈다. 자동 시작을 꺼 두었어도 그렇다.
    REQUIRE(scene.Spawn([](StateTreeComponent& value) noexcept {
        value.SetStartLogicAutomatically(false);
        return true;
    }));
    const ObjectHandle waiting = scene.brain;
    REQUIRE(Run(scene, scene.actor, GuardTree));
    CHECK(scene.brain == waiting);
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Root.Low"));
    CHECK(scene.logs.CountContaining(LogLevel::Warning, "") == 0);
}

// AI Controller면 더한 컴포넌트를 brain으로 지정한다.
TEST(RunStateTree_AssignsBrain) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    auto spawned = scene.world.Current().SpawnActor<AiController>();
    REQUIRE(spawned && scene.Settle());
    const ObjectHandle controller = spawned.Value();
    CHECK(BrainOf(scene, controller).IsNull());
    REQUIRE(Run(scene, controller, GuardTree));
    const ObjectHandle component = scene.brain;
    CHECK(!component.IsNull() && BrainOf(scene, controller) == component);
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Root.Low"));
    REQUIRE(Run(scene, controller, ArcherTree));
    CHECK(scene.brain == component && BrainOf(scene, controller) == component);
    REQUIRE(scene.Settle());
    CHECK(scene.Running() && scene.PathIs("Bow.Low"));
}

// Actor가 아니거나 참조가 비었으면 아무것도 바꾸지 않는다.
TEST(RunStateTree_RejectsBadArguments) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    auto spawned = scene.world.Current().SpawnActor<Actor>();
    REQUIRE(spawned && scene.SpawnTree(GuardTree));
    World& world = scene.world.Current();
    StateTreeSoftReference guard(scene.world.allocator);
    const StateTreeSoftReference empty(scene.world.allocator);
    REQUIRE(scene.Refer(GuardTree, guard));
    CHECK(RunStateTree(world, {}, guard).Error() == ErrorCode::InvalidArgument);
    CHECK(RunStateTree(world, scene.brain, guard).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.Count(LogLevel::Warning,
                           "RunStateTree: the actor is null or is not an actor") == 2);
    CHECK(RunStateTree(world, spawned.Value(), empty).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.Count(LogLevel::Warning,
                           "RunStateTree: actor {Actor} was given no state tree") == 1);
    CHECK(world.FindComponent(spawned.Value(), TypeIdOf<StateTreeComponent>()).IsNull());
}

// 노드 콜백 안에서는 자기 tree를 바꾸지 못하고, 돌던 tree는 그대로 돈다.
TEST(RunStateTree_BusyInsideNode) {
    BrainScene<> scene;
    const ObjectHandle probe = scene.tree.Task(scene.tree.root, "Self");
    REQUIRE(!probe.IsNull() && scene.Open());
    ErrorCode error = ErrorCode::None;
    ActionAt runs(TestCall::Tick, [&](StateTreeExecutionContext&) noexcept {
        StateTreeSoftReference reference(scene.game.allocator);
        CHECK(reference.asset.TryAssign(TreeAsset(GuardTree), StringView()));
        error = RunStateTree(scene.game.Current(), scene.actor, reference).Error();
    });
    scene.tree.Get<ProbeTask>(probe)->callback = &runs;
    REQUIRE(scene.Set());
    scene.Frames(2);
    CHECK(runs.Done() && error == ErrorCode::Busy);
    CHECK(scene.Running() && scene.Status() == StateTreeRunStatus::Running);
}

} // namespace run_state_tree_tests_file

} // namespace rocks::test
