#include "StateTreeComponentAssetTestSupport.h"

#include <CoreTypeBindings/CoreValueTypes.generated.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectFieldView.h>
#include <Platform/Fatal.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareDistanceCondition.h>
#include <StateTree/Conditions/StateTreeCompareDistanceConditionInstanceData.generated.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

// World의 객체로 들어가는 binding 시험이다(Docs/Design/StateTree 12.10절, SR6f): 문맥 Actor의 뿌리
// 컴포넌트 필드 읽기, 로드된 에셋 찾기.
namespace rocks::test {

namespace state_tree_object_binding_tests_file {

namespace {

using namespace gameplay_state_tree_test;
using DistanceNode = StateTreeCompareDistanceCondition;
using DistanceData = StateTreeCompareDistanceConditionInstanceData;

constexpr Vec3d ActorPlace(100.0, -200.0, 300.0);

// 도구 이름이 name인 필드다.
template <class T>
StateTreeBindingSegment ClassSegment(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> shown = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(shown.Data(), shown.Size()) == name) {
            StateTreeBindingSegment segment;
            segment.field = field.id;
            return segment;
        }
    }

    platform::Fatal("binding test field missing");
}

ObjectHandle Loaded(const StateTreeWorldAccess& access,
                    const SoftObjectRef<Object>& reference) noexcept {
    auto found = access.FindLoaded(reference);
    CHECK(static_cast<bool>(found));
    return found ? found.Value() : ObjectHandle{};
}

} // namespace

// Actor.rootComponent.relativeTransform.translation이 거리 condition의 입력이 된다.
TEST(StateTreeObjectBinding_ReadsTheRootComponent) {
    GameWorld game;
    ActorTree tree(GeneratedType<StateTreeComponentSchema>::Id());
    REQUIRE(tree.ready && game.Start());
    const ObjectHandle near = tree.Child(tree.root, "Near");
    REQUIRE(!near.IsNull() && !tree.Child(tree.root, "Far").IsNull());
    const ObjectHandle condition = tree.scene.Node<DistanceNode>(tree.tree, "Distance");
    REQUIRE(tree.scene.AddEnterCondition(near, condition));
    DistanceNode* const node = tree.Get<DistanceNode>(condition);
    REQUIRE(node != nullptr);
    node->instance.target = ActorPlace;
    // 복사를 건너뛴 condition은 남은 값과 상관없이 거짓이다.
    node->instance.source = ActorPlace;
    const StateTreeBindingSegment source[] = {
        ClassSegment<Actor>("rootComponent"), ClassSegment<SceneComponent>("relativeTransform"),
        state_tree_binding_test::Segment(
            state_tree_binding_test::FieldOf(tree.scene, TypeIdOf<Transform>(), "translation"))};
    const StateTreeBindingSegment input = FieldSegment<DistanceData>(tree, "source");
    REQUIRE(state_tree_binding_test::Bind(tree.scene, tree.tree,
                                          tree.Schema().ContextDataDescs()[0].id,
                                          Span<const StateTreeBindingSegment>(source), node->id,
                                          Span<const StateTreeBindingSegment>(&input, 1)));
    const SharedPtr<const StateTreeTemplate> templ = tree.Build();
    REQUIRE(templ.Get() != nullptr);
    CHECK(templ->NeedsObjectAccess());

    ActorRun there(templ, game, game.SpawnAt(ActorPlace), {});
    CHECK(there.Start() == StateTreeRunStatus::Running && there.run.ActiveIs("Root.Near"));
    ActorRun away(templ, game, game.SpawnAt(Vec3d(1.0, 2.0, 3.0)), {});
    CHECK(away.Start() == StateTreeRunStatus::Running && away.run.ActiveIs("Root.Far"));
    // 뿌리 컴포넌트가 없는 Actor다.
    ActorRun bare(templ, game, game.Spawn<Actor>(), {});
    CHECK(bare.Start() == StateTreeRunStatus::Running && bare.run.ActiveIs("Root.Far"));
}

// Soft 참조는 이미 로드된 에셋만 찾고 로드를 시작하지 않는다. 에셋은 World의 것이 아닌 registry에
// 있다.
TEST(StateTreeObjectBinding_FindsLoadedAssets) {
    AssetBrainScene scene;
    REQUIRE(scene.Open());
    SoftObjectRef<Object> guard(scene.world.allocator);
    REQUIRE(guard.TryAssign(TreeAsset(GuardTree), StringView()));
    const StateTreeWorldAccess access(scene.world.Current(), {});
    CHECK(Loaded(access, guard).IsNull());
    REQUIRE(scene.Settle());
    CHECK(Loaded(access, guard).IsNull());

    REQUIRE(scene.SpawnTree(GuardTree) && scene.Settle());
    const ObjectHandle loaded = Loaded(access, guard);
    REQUIRE(!loaded.IsNull());
    CHECK(access.IsA(loaded, TypeIdOf<StateTree>()));

    // 다시 참조로 만들면 같은 것이다.
    SoftObjectRef<Object> made(scene.world.allocator);
    REQUIRE(access.MakeSoftReference(loaded, made));
    CHECK(made == guard);

    SoftObjectRef<Object> other(scene.world.allocator);
    CHECK(Loaded(access, other).IsNull());
    REQUIRE(other.TryAssign(TreeAsset(GuardTree), "Nobody"));
    CHECK(Loaded(access, other).IsNull());
    REQUIRE(other.TryAssign(TreeAsset(MissingTree), StringView()));
    CHECK(Loaded(access, other).IsNull());

    // World의 실행 문맥 안에서도 에셋의 필드를 읽고 참조를 만든다. World 객체도 전처럼 읽는다.
    ObjectAccessScope scope(scene.world.Current().Access());
    REQUIRE(made.TryAssign(AssetId{}, StringView()));
    REQUIRE(access.MakeSoftReference(loaded, made));
    CHECK(made == guard);
    ObjectFieldView view(scene.world.allocator);
    REQUIRE(access.OpenField(view, loaded, TypeIdOf<StateTree>(),
                             ClassSegment<StateTree>("subTrees").field));
    CHECK(static_cast<const ObjectRefArray<StateTreeState>*>(view.Value())->Size() != 0);
    CHECK(access.OpenField(view, scene.actor, TypeIdOf<Actor>(),
                           ClassSegment<Actor>("rootComponent").field));
    CHECK(access.IsA(scene.actor, TypeIdOf<Actor>()));
}

} // namespace state_tree_object_binding_tests_file

} // namespace rocks::test
