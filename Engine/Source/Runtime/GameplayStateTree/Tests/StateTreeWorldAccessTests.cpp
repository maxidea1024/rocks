#include "GameplayStateTreeTestSupport.h"

#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunction.generated.h>
#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunction.h>
#include <GameplayStateTree/PropertyFunctions/StateTreeGetActorLocationPropertyFunctionInstanceData.generated.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.h>
#include <StateTree/Conditions/StateTreeCompareDistanceConditionInstanceData.generated.h>

// 노드가 World에 닿는 길의 시험이다(Docs/Design/StateTree 12.2·12.5절, SR6a).
namespace rocks::test {

namespace state_tree_world_access_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using LocationNode = StateTreeGetActorLocationPropertyFunction;
using LocationData = StateTreeGetActorLocationPropertyFunctionInstanceData;
using DistanceNode = StateTreeCompareDistanceCondition;
using DistanceData = StateTreeCompareDistanceConditionInstanceData;

constexpr const char* NoAccessError =
    "State Tree ({Asset}) needs object access to test objects ({Code})";
constexpr const char* NoServiceError =
    "State Tree ({Asset}) needs {Service} from its object access ({Code})";
constexpr Vec3d ActorPlace(100.0, -200.0, 300.0);

} // namespace

TEST(StateTreeWorldAccess_SeesTheWorld) {
    GameWorld game;
    REQUIRE(game.Start());
    World& world = game.Current();
    const ObjectHandle actor = game.SpawnAt(ActorPlace);
    const ObjectHandle bare = game.Spawn<Actor>();
    REQUIRE(!actor.IsNull() && !bare.IsNull());
    const ObjectHandle root = game.RootOf(actor);
    const StateTreeWorldAccess access(world, actor);
    CHECK(&access.GetWorld() == &world && access.Owner() == actor);
    CHECK(access.FindService<StateTreeWorldAccess>() == &access);
    CHECK(access.FindServiceByKey(&access) == nullptr);
    CHECK(access.IsValid(actor) && access.IsValid(root) && !access.IsValid({}));
    CHECK(access.IsA(actor, TypeIdOf<Actor>()) && !access.IsA(actor, TypeIdOf<Pawn>()));
    CHECK(access.ActorLocation(actor) == ActorPlace);
    CHECK(access.ActorLocation(bare) == Vec3d() && access.ActorLocation(root) == Vec3d());
    CHECK(access.ActorLocation({}) == Vec3d());

    // 파괴를 기다리는 것과 그 Component는 없는 것이다.
    auto extra = world.AddComponent<SceneComponent>(bare);
    REQUIRE(extra && access.IsValid(extra.Value()));
    REQUIRE(world.DestroyComponent(extra.Value()));
    CHECK(access.Inspect(extra.Value()) == StateTreeObjectState::Missing);
    CHECK(access.IsValid(bare));
    REQUIRE(world.DestroyActor(actor));
    CHECK(access.Inspect(actor) == StateTreeObjectState::Missing);
    CHECK(access.Inspect(root) == StateTreeObjectState::Missing);
    CHECK(access.ActorLocation(actor) == Vec3d());
    CHECK(!access.IsA(actor, TypeIdOf<Actor>()));
}

// World 접근을 바란 노드가 있는 tree는 그것이 없는 실행을 거부한다.
TEST(StateTreeWorldAccess_RequiredByNodes) {
    state_tree_test::TreeLogs logs(LogLevel::Error);
    LogInstallScope installed(logs.logs);
    GameWorld game;
    ActorTree tree(TypeId{});
    REQUIRE(tree.ready && game.Start());
    const StateTreeWorldAccess* seen[2]{};
    for (usize index = 0; index < 2; ++index) {
        TestWorldTask* const task = tree.AddTask<TestWorldTask>(index == 0 ? "W1" : "W2");
        REQUIRE(task != nullptr);
        task->seen = &seen[index];
    }

    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsObjectAccess());
    REQUIRE(templ->ObjectServices().Size() == 1);
    CHECK(StringView(templ->ObjectServices()[0].name) == "StateTreeWorldAccess");

    ExecRun none(templ, tree.scene.env.allocator);
    REQUIRE(none.ready);
    CHECK(none.context.Start() == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoAccessError) == 1);
    CHECK(logs.Count(LogLevel::Error, NoServiceError) == 0);

    const StateTreeObjectAccess plain(tree.scene.registry, tree.scene.access);
    ExecRun other(templ, tree.scene.env.allocator);
    REQUIRE(other.ready);
    other.context.SetObjectAccess(&plain);
    CHECK(other.context.Start() == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoServiceError) == 1);
    CHECK(logs.CountContaining(LogLevel::Error, "needs StateTreeWorldAccess") == 1);
    CHECK(seen[0] == nullptr && seen[1] == nullptr);

    const StateTreeWorldAccess access(game.Current(), game.Spawn<Actor>());
    ExecRun run(templ, tree.scene.env.allocator);
    REQUIRE(run.ready);
    run.context.SetObjectAccess(&access);
    CHECK(run.context.Start() == StateTreeRunStatus::Running);
    CHECK(seen[0] == &access && seen[1] == &access);
    CHECK(run.context.Tick(0.1f) == StateTreeRunStatus::Running);
    // 이미 도는 tree도 World 접근이 없으면 돌지 않는다.
    run.context.SetObjectAccess(&plain);
    CHECK(run.context.Tick(0.1f) == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoServiceError) == 2);
    CHECK(run.context.Stop() == StateTreeRunStatus::Failed);
    CHECK(logs.Count(LogLevel::Error, NoServiceError) == 3);
    run.context.SetObjectAccess(&access);
    CHECK(run.context.Stop() == StateTreeRunStatus::Stopped);
}

// 문맥 Actor의 위치가 거리 condition의 입력이 된다.
TEST(StateTreeWorldAccess_ActorLocationFunction) {
    GameWorld game;
    ActorTree tree(GeneratedType<StateTreeComponentSchema>::Id());
    REQUIRE(tree.ready && game.Start());
    const ObjectHandle near = tree.Child(tree.root, "Near");
    REQUIRE(!near.IsNull() && !tree.Child(tree.root, "Far").IsNull());
    const ObjectHandle function = tree.scene.Node<LocationNode>(tree.tree, "Location");
    REQUIRE(tree.scene.Add(tree.tree, &StateTree::propertyFunctions, function));
    const ObjectHandle condition = tree.scene.Node<DistanceNode>(tree.tree, "Distance");
    REQUIRE(tree.scene.AddEnterCondition(near, condition));
    tree.Get<DistanceNode>(condition)->instance.target = ActorPlace;
    const Guid functionId = tree.Get<LocationNode>(function)->id;
    const StateTreeBindingSegment input = FieldSegment<LocationData>(tree, "input");
    REQUIRE(state_tree_binding_test::Bind(tree.scene, tree.tree,
                                          tree.Schema().ContextDataDescs()[0].id,
                                          Span<const StateTreeBindingSegment>(), functionId,
                                          Span<const StateTreeBindingSegment>(&input, 1)));
    REQUIRE(state_tree_parameter_test::Link(
        tree, functionId, FieldSegment<LocationData>(tree, "output"),
        tree.Get<DistanceNode>(condition)->id, FieldSegment<DistanceData>(tree, "source")));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);

    ActorRun there(templ, game, game.SpawnAt(ActorPlace), {});
    CHECK(there.Start() == StateTreeRunStatus::Running && there.run.ActiveIs("Root.Near"));
    ActorRun away(templ, game, game.SpawnAt(Vec3d(1.0, 2.0, 3.0)), {});
    CHECK(away.Start() == StateTreeRunStatus::Running && away.run.ActiveIs("Root.Far"));
}

} // namespace state_tree_world_access_tests_file

} // namespace rocks::test
