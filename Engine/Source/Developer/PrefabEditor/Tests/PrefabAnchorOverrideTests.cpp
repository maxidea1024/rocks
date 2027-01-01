#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <TestSupport/Test.h>
#include "PrefabOverrideTestScene.h"

// 최상위 root relativeTransform override 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.6절
// PF5d3 — P4-D10 해제): 앵커 있는 추적 인스턴스는 최상위 root·추가 루트 root의 relative를 수집·
// 왕복·되돌리기하고, 앵커 없는 root(추적하지 않은 spawn·부착 변경)는 지금처럼 건너뛴다.
namespace rocks::prefab_override_test::anchor_file {

using world_fixture::SubobjectActor;

namespace {

// 추적 인스턴스 Guid다.
constexpr Guid FirstInstance{0x50414e43, 1};
constexpr Guid SecondInstance{0x50414e43, 2};
constexpr Guid ThirdInstance{0x50414e43, 3};
// 편집 중 더한 추가 루트의 NodeGuid다.
constexpr Guid BuilderNode{0x50414e44, 1};
// 원형 root 높이·인스턴스에서 옮긴 위치(cm)다.
constexpr double RootHeight = 30.0;
constexpr double MovedX = 15.0;
constexpr double MovedHeight = 80.0;
// 두 번째 추적 인스턴스의 원점 높이(cm)다.
constexpr double SecondHeight = 400.0;

Transform At(double x, double y, double z) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, z);
    return at;
}

bool SameTranslation(const Transform& transform, const Vec3d& expected) noexcept {
    return transform.translation == expected;
}

Transform RelativeOf(World& world, ObjectHandle scene) noexcept {
    auto relative = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    CHECK(relative);
    return relative ? relative.Value() : Transform::Identity();
}

// root의 relative 위치를 (MovedX, 0, MovedHeight)로 옮긴다.
bool MoveRoot(World& world, ObjectHandle root) noexcept {
    return world
        .With<SceneComponent>(root,
                              [](SceneComponent& value) noexcept {
                                  return value.SetRelativeLocation(Vec3d(MovedX, 0.0, MovedHeight));
                              })
        .IsOk();
}

// 추적 spawn이다(instance·transform·set, nodes는 원형 노드 순서).
Result<PrefabSpawnResult> SpawnTracked(CollectScene& scene,
                                       const SharedPtr<const PrefabArchetype>& archetype,
                                       Array<ObjectHandle>& nodes, Guid instance,
                                       const Transform& at, const PrefabOverrideSet* set = nullptr,
                                       Array<PrefabSpawnedNode>* added = nullptr) noexcept {
    if (auto sized = nodes.TryResize(archetype->NodeInfo().Size()); !sized) {
        return Result<PrefabSpawnResult>::Failure(sized.Error());
    }

    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.instanceGuid = instance;
    params.tracked = true;
    params.transform = at;
    params.overrides = set;
    params.issues = &scene.spawnIssues;
    return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View(), added);
}

// 원형 루트 SubobjectActor 하나(root relative 높이 RootHeight)의 archetype이다.
SharedPtr<const PrefabArchetype> MakeOwner(CollectScene& scene, ObjectHandle& owner) noexcept {
    owner = scene.Author<SubobjectActor>();
    const ObjectHandle root = scene.RootOf(*scene.source, owner);
    CHECK(!root.IsNull());
    CHECK(scene.source->With<SceneComponent>(root, [](SceneComponent& value) noexcept {
        return value.SetRelativeLocation(Vec3d(0.0, 0.0, RootHeight));
    }));
    const ObjectHandle roots[] = {owner};
    return scene.Make(roots);
}

// nodes에서 handle의 원형 주소 번호다(없으면 0).
uint32 AddressIn(Span<const ObjectHandle> nodes, ObjectHandle handle) noexcept {
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index] == handle) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

Result<void> Revert(CollectScene& scene, const PrefabArchetype& archetype, const Guid& instance,
                    Span<const ObjectHandle> nodes, ObjectHandle node, const char* field,
                    AssetDiagnostic& failure) noexcept {
    const PathStep steps[] = {{FieldOf<SceneComponent>(field)}};
    PrefabCollectInput input;
    input.instanceGuid = instance;
    input.nodes = nodes;
    return RevertPrefabOverride(*scene.prefabs, archetype, input, node,
                                PropertyPath{Span<const PathStep>(steps), {}}, nullptr, &failure);
}

} // namespace

// 추적 인스턴스의 최상위 root relative 이동은 relativeTransform 멤버 값 항목이다. 다른 원점으로
// 추적 다시 spawn하면 relative는 같은 값이고 원점은 새 앵커다. 추적하지 않은 spawn은 바뀐 값을
// 굽는다(바뀐 relative × 인스턴스 Transform).
TEST(PrefabAnchor_TopRootRelativeOverrideRoundTrip) {
    CollectScene scene(301);
    REQUIRE(scene.ready);
    ObjectHandle owner;
    auto archetype = MakeOwner(scene, owner);
    REQUIRE(archetype);
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(owner));
    REQUIRE(ownerAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = SpawnTracked(scene, archetype, nodes, FirstInstance, At(SpawnX, SpawnY, 0.0));
    REQUIRE(spawned);
    const ObjectHandle root = scene.RootOf(*scene.target, nodes[ownerAddress - 1]);
    REQUIRE(scene.target->GetComponentAnchor(root));
    REQUIRE(MoveRoot(*scene.target, root));

    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(set.values.Size() == 1);
    const Guid path[] = {FieldOf<SceneComponent>("relativeTransform"),
                         FieldOf<Transform>("translation")};
    CHECK(set.values[0].address == AddressIn(nodes.View(), root));
    CHECK(SameGuids(set.values[0].path, path));

    Array<ObjectHandle> again(scene.allocator);
    const Transform second = At(0.0, 0.0, SecondHeight);
    auto respawned = SpawnTracked(scene, archetype, again, SecondInstance, second, &set);
    REQUIRE(respawned);
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle againRoot = scene.RootOf(*scene.target, again[ownerAddress - 1]);
    CHECK(SameTranslation(RelativeOf(*scene.target, againRoot), Vec3d(MovedX, 0.0, MovedHeight)));
    auto anchor = scene.target->GetComponentAnchor(againRoot);
    REQUIRE(anchor);
    CHECK(SameTranslation(anchor.Value(), second.translation));

    // 추적하지 않은 spawn(원점 SpawnX·SpawnY)은 바뀐 값을 굽는다.
    Array<ObjectHandle> baked(scene.allocator);
    REQUIRE(scene.Spawn(archetype, baked, &set));
    const ObjectHandle bakedRoot = scene.RootOf(*scene.target, baked[ownerAddress - 1]);
    CHECK(SameTranslation(RelativeOf(*scene.target, bakedRoot),
                          Vec3d(MovedX + SpawnX, SpawnY, MovedHeight)));
    CHECK(scene.target->GetComponentAnchor(bakedRoot).Error() == ErrorCode::NotFound);
}

// 앵커 없는 최상위 root는 relativeTransform을 수집하지 않고 되돌리기는 Unsupported다: 추적하지
// 않은 spawn(구운 값), 부착을 바꿔 앵커가 지워진 추적 인스턴스 root.
TEST(PrefabAnchor_UnanchoredTopRootSkipped) {
    CollectScene scene(302);
    REQUIRE(scene.ready);
    ObjectHandle owner;
    auto archetype = MakeOwner(scene, owner);
    REQUIRE(archetype);
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(owner));
    REQUIRE(ownerAddress != 0);

    Array<ObjectHandle> baked(scene.allocator);
    auto untracked = scene.Spawn(archetype, baked);
    REQUIRE(untracked);
    const ObjectHandle bakedRoot = scene.RootOf(*scene.target, baked[ownerAddress - 1]);
    REQUIRE(MoveRoot(*scene.target, bakedRoot));

    Array<ObjectHandle> nodes(scene.allocator);
    auto tracked = SpawnTracked(scene, archetype, nodes, FirstInstance, At(SpawnX, 0.0, 0.0));
    REQUIRE(tracked);
    const ObjectHandle root = scene.RootOf(*scene.target, nodes[ownerAddress - 1]);
    const ObjectHandle outside = scene.Outside<SubobjectActor>();
    const ObjectHandle outsideRoot = scene.RootOf(*scene.target, outside);
    REQUIRE(scene.target->With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { return value.AttachTo(outsideRoot); }));
    CHECK(scene.target->GetComponentAnchor(root).Error() == ErrorCode::NotFound);
    REQUIRE(MoveRoot(*scene.target, root));

    struct Case {
        const PrefabSpawnResult* spawned;
        Span<const ObjectHandle> nodes;
        ObjectHandle root;
    };

    const Case cases[] = {{&untracked.Value(), baked.View(), bakedRoot},
                          {&tracked.Value(), nodes.View(), root}};
    for (const Case& entry : cases) {
        PrefabOverrideSet set(scene.allocator);
        REQUIRE(scene.Collect(*archetype, *entry.spawned, entry.nodes, set));
        CHECK(set.values.IsEmpty());
        AssetDiagnostic failure;
        auto reverted = Revert(scene, *archetype, entry.spawned->instanceGuid, entry.nodes,
                               entry.root, "relativeTransform", failure);
        REQUIRE(!reverted);
        CHECK(reverted.Error() == ErrorCode::Unsupported);
        CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    CHECK(scene.issues.IsEmpty());
}

// 앵커 있는 최상위 root의 relativeTransform 되돌리기는 원형 값으로 돌아가고 앵커는 그대로다(그 뒤
// 수집은 빈 집합). attachParent는 여전히 spawn이 정해 Unsupported다.
TEST(PrefabAnchor_TopRootRelativeRevert) {
    CollectScene scene(303);
    REQUIRE(scene.ready);
    ObjectHandle owner;
    auto archetype = MakeOwner(scene, owner);
    REQUIRE(archetype);
    const uint32 ownerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(owner));
    REQUIRE(ownerAddress != 0);
    Array<ObjectHandle> nodes(scene.allocator);
    const Transform at = At(SpawnX, SpawnY, 0.0);
    auto spawned = SpawnTracked(scene, archetype, nodes, FirstInstance, at);
    REQUIRE(spawned);
    const ObjectHandle root = scene.RootOf(*scene.target, nodes[ownerAddress - 1]);
    REQUIRE(MoveRoot(*scene.target, root));

    AssetDiagnostic failure;
    REQUIRE(Revert(scene, *archetype, spawned.Value().instanceGuid, nodes.View(), root,
                   "relativeTransform", failure));
    CHECK(SameTranslation(RelativeOf(*scene.target, root), Vec3d(0.0, 0.0, RootHeight)));
    auto anchor = scene.target->GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(SameTranslation(anchor.Value(), at.translation));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(set.values.IsEmpty());
    CHECK(scene.issues.IsEmpty());

    auto parent = Revert(scene, *archetype, spawned.Value().instanceGuid, nodes.View(), root,
                         "attachParent", failure);
    REQUIRE(!parent);
    CHECK(parent.Error() == ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabOverridePathInvalid);
}

// 추가 루트 Actor root의 relative: 편집 중 더한 루트(앵커 없음)는 Record에 relativeTransform이
// 없고, 그 집합으로 추적 spawn한 추가 루트는 앵커가 생겨 옮긴 relative가 Record로 왕복한다.
TEST(PrefabAnchor_AddedRootRelativeRoundTrip) {
    CollectScene scene(304);
    REQUIRE(scene.ready);
    ObjectHandle owner;
    auto archetype = MakeOwner(scene, owner);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = SpawnTracked(scene, archetype, nodes, FirstInstance, At(SpawnX, 0.0, 0.0));
    REQUIRE(spawned);
    const ObjectHandle builder = scene.Outside<SubobjectActor>();
    AddedGuids guids;
    guids.Add(builder, BuilderNode);
    const ObjectHandle addedRoots[] = {builder};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(!set.added.IsEmpty());

    // 추가 루트의 root component 위치다(added 대응에서 찾는다).
    auto rootIndexOf = [&](const Array<PrefabSpawnedNode>& added) noexcept {
        const ObjectHandle addedRoot = scene.RootOf(*scene.target, added[0].handle);
        usize found = added.Size();
        for (usize index = 0; index < added.Size(); ++index) {
            found = added[index].handle == addedRoot ? index : found;
        }

        return found;
    };

    Array<ObjectHandle> again(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto respawned =
        SpawnTracked(scene, archetype, again, SecondInstance, At(0.0, 0.0, 0.0), &set, &added);
    REQUIRE(respawned);
    REQUIRE(added.Size() == set.added.Size());
    const usize rootIndex = rootIndexOf(added);
    REQUIRE(rootIndex < added.Size());
    CHECK(!RecordHas(scene.allocator, set.added[rootIndex].record,
                     FieldOf<SceneComponent>("relativeTransform")));
    const ObjectHandle addedRoot = added[rootIndex].handle;
    REQUIRE(scene.target->GetComponentAnchor(addedRoot));
    REQUIRE(MoveRoot(*scene.target, addedRoot));

    PrefabCollectInput repeatInput;
    repeatInput.instanceGuid = respawned.Value().instanceGuid;
    repeatInput.nodes = again.View();
    repeatInput.added = added.View();
    PrefabOverrideSet moved(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, repeatInput, moved, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(moved.added.Size() == set.added.Size());
    CHECK(RecordHas(scene.allocator, moved.added[rootIndex].record,
                    FieldOf<SceneComponent>("relativeTransform")));
    CHECK(!RecordHas(scene.allocator, moved.added[rootIndex].record,
                     FieldOf<SceneComponent>("attachParent")));

    Array<ObjectHandle> third(scene.allocator);
    Array<PrefabSpawnedNode> thirdAdded(scene.allocator);
    REQUIRE(SpawnTracked(scene, archetype, third, ThirdInstance, At(0.0, 0.0, 0.0), &moved,
                         &thirdAdded));
    CHECK(scene.spawnIssues.IsEmpty());
    REQUIRE(thirdAdded.Size() == moved.added.Size());
    CHECK(SameTranslation(RelativeOf(*scene.target, thirdAdded[rootIndexOf(thirdAdded)].handle),
                          Vec3d(MovedX, 0.0, MovedHeight)));
}

} // namespace rocks::prefab_override_test::anchor_file
