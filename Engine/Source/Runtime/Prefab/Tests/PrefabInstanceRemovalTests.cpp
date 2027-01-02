#include "PrefabInstanceTestScene.h"
#include "PrefabRemovedTestSupport.h"

#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 추적 인스턴스를 World에서 없애고 되살리는 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.17절 PF10b2): 같은 handle·Entity ID·앵커·장부, 일부만 남은 인스턴스, 없는 동안 잃은 노드,
// 실패해도 그대로인 상태와 다시 시도.
using namespace rocks;
using namespace rocks::prefab_instance_test_support;
using prefab_removed_test::RemovedScene;
using world_fixture::PlacedActor;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;

namespace prefab_instance_removal_tests_file {

namespace {

constexpr double MovedRootY = 25.0;

Guid EntityOf(World& world, ObjectHandle actor) noexcept {
    auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    return entity ? entity.Value() : Guid{};
}

struct FailingRegistration {
    World& world;
    uint32 left = 0;
};

// 등록을 마치는 순간 그 Actor를 없앤다. 편집 World에서 묶음 편입이 실패하는 길이다.
Result<void> DestroyOnRegister(PlacedActor& actor, PlacedActor::Moment moment,
                               void* user) noexcept {
    auto& failing = *static_cast<FailingRegistration*>(user);
    if (moment == PlacedActor::Moment::Registered && failing.left != 0) {
        --failing.left;
        CHECK(failing.world.DestroyActor(actor.Handle()));
    }

    return Result<void>::Success();
}

struct RegisterHookScope {
    explicit RegisterHookScope(FailingRegistration& failing) noexcept {
        PlacedActor::SetHook(&DestroyOnRegister, &failing);
    }

    ~RegisterHookScope() {
        PlacedActor::SetHook(nullptr, nullptr);
    }
};

} // namespace

// 없애면 항목과 Actor가 사라지고 id가 낡는다. 되살리면 handle, 값, Entity ID, 앵커, 장부 칸,
// 레벨 표지가 같고 새 id로 찾는다. 다른 인스턴스는 그대로다. 두 번 되풀이한다(redo·undo).
TEST(PrefabInstance_RemoveAndRestore) {
    InstanceScene scene(20, WorldKind::Editor);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    const ObjectHandle authored[] = {scene.Author<SubobjectActor>(),
                                     scene.Author<SubobjectActor>()};
    Transform rootPlace = Transform::Identity();
    rootPlace.translation = Vec3d(RootX, 0, 0);
    REQUIRE(PlaceSourceRoot(scene, authored[1], rootPlace));
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(BeginSet(*archetype, set));
    REQUIRE(AddRootActor(set, GeneratedType<SaveActor>::Id(), AddedNode));
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.overrides = &set;
    params.transform.translation = Vec3d(SpawnX, 0, 0);
    params.fromLevel = true;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    auto neighbor = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(SecondInstance));
    REQUIRE(neighbor);
    const Array<ObjectHandle>& actors = spawned.Value().actors;
    REQUIRE(actors.Size() == 3);

    // 사용자가 둘째 루트를 옮겼다.
    const ObjectHandle moved = RootOf(world, actors[1]);
    Transform edited = RelativeOf(world, moved);
    edited.translation.y = MovedRootY;
    REQUIRE(world.With<SceneComponent>(
        moved, [&](SceneComponent& value) noexcept { return value.SetRelativeTransform(edited); }));

    Guid entities[3];
    for (usize index = 0; index < actors.Size(); ++index) {
        entities[index] = EntityOf(world, actors[index]);
    }

    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryAppend(scene.prefabs->FindInstance(spawned.Value().instance)->nodes.View()));
    const Vec3d before = WorldMatrixOf(world, moved).GetTranslation();
    PrefabInstanceId id = spawned.Value().instance;
    for (uint32 round = 0; round < 2; ++round) {
        RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
        REQUIRE(removed.Remove(id));
        CHECK(removed.hold.Size() == removed.nodes.Size());
        CHECK(scene.prefabs->FindInstance(id) == nullptr);
        CHECK(!scene.prefabs->FindInstanceByGuid(FirstInstance).IsValid());
        CHECK(scene.prefabs->InstanceCount() == 1);
        CHECK(scene.prefabs->UsageCount() == 1);
        CHECK(removed.state.fromLevel);
        REQUIRE(removed.state.record);
        CHECK(removed.state.record->actors.Size() == 3);
        CHECK(removed.state.liveNodes.Size() == nodes.Size());
        CHECK(removed.state.liveAdded.Size() == 1);
        for (usize index = 0; index < actors.Size(); ++index) {
            CHECK(!world.With<Actor>(actors[index], [](Actor&) noexcept {}));
            CHECK(world.FindActorByEntityId(entities[index]).IsNull());
        }

        Array<RootRef<Object>> held(scene.allocator);
        REQUIRE(removed.Revive(held));
        auto restored = scene.prefabs->RestoreInstance(removed.state, held.View());
        REQUIRE(restored);
        CHECK(!removed.state.record);
        CHECK(restored.Value() != id);
        CHECK(scene.prefabs->FindInstance(id) == nullptr);
        id = restored.Value();
        CHECK(scene.prefabs->FindInstanceByGuid(FirstInstance) == id);
        CHECK(scene.prefabs->InstanceCount() == 2);
        CHECK(scene.prefabs->UsageCount() == 1);
        const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
        REQUIRE(record != nullptr);
        CHECK(record->liveActors == 3);
        CHECK(record->lostNodes.IsEmpty() && record->unapplied.IsEmpty());
        REQUIRE(record->nodes.Size() == nodes.Size());
        for (usize index = 0; index < nodes.Size(); ++index) {
            CHECK(record->nodes[index] == nodes[index]);
        }

        REQUIRE(record->actors.Size() == 3);
        for (usize index = 0; index < actors.Size(); ++index) {
            CHECK(record->actors[index] == actors[index]);
            CHECK(EntityOf(world, actors[index]) == entities[index]);
            CHECK(world.FindActorByEntityId(entities[index]) == actors[index]);
            CHECK(scene.prefabs->InstanceOf(actors[index]) == id);
            CHECK(world.IsActorFromLevel(actors[index]));
        }

        CHECK(SameTransform(RelativeOf(world, moved), edited));
        CHECK(WorldMatrixOf(world, moved).GetTranslation() == before);
        CHECK(world.GetComponentAnchor(moved));
    }

    // 앵커와 장부 통지가 그대로 일한다.
    Transform place = params.transform;
    place.translation.z = MovedZ;
    REQUIRE(SetPrefabInstanceTransform(*scene.prefabs, id, place));
    CHECK(Near(WorldMatrixOf(world, moved).GetTranslation().z, MovedZ));
    for (const ObjectHandle actor : actors) {
        REQUIRE(world.DestroyActor(actor));
    }

    REQUIRE(world.Settle());
    CHECK(scene.prefabs->FindInstance(id) == nullptr);
    CHECK(scene.prefabs->InstanceCount() == 1);
    CHECK(scene.prefabs->FindInstance(neighbor.Value().instance) != nullptr);
}

// 사용자가 이미 지운 Actor는 없앨 때도 되살릴 때도 들지 않고, 잃은 노드로 적지도 않는다.
TEST(PrefabInstance_RemoveKeepsEarlierDeletes) {
    InstanceScene scene(21, WorldKind::Editor);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    const ObjectHandle authored[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>()};
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    REQUIRE(spawned);
    const ObjectHandle kept = spawned.Value().actors[1];
    REQUIRE(world.DestroyActor(spawned.Value().actors[0]));
    REQUIRE(world.Settle());

    RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
    REQUIRE(removed.Remove(spawned.Value().instance));
    REQUIRE(removed.state.record->actors.Size() == 1);
    CHECK(removed.state.record->actors[0] == kept);
    CHECK(removed.state.liveNodes.Size() == 1);
    CHECK(removed.state.entityIds.Size() == 1 && removed.state.rootFrames.Size() == 1);

    Array<RootRef<Object>> held(scene.allocator);
    REQUIRE(removed.Revive(held));
    auto restored = scene.prefabs->RestoreInstance(removed.state, held.View());
    REQUIRE(restored);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(restored.Value());
    REQUIRE(record != nullptr);
    CHECK(record->liveActors == 1 && record->actors.Size() == 1);
    CHECK(record->lostNodes.IsEmpty() && record->unapplied.IsEmpty());
    CHECK(FindPrefabNode(*scene.prefabs, restored.Value(), RootNode(*archetype, 1)).Value() ==
          kept);
    CHECK(!FindPrefabNode(*scene.prefabs, restored.Value(), RootNode(*archetype, 0)));
}

// 없는 동안 만들 수 없게 된 노드는 잃은 노드다. 원형 노드는 lostNodes에, 추가 노드는 unapplied에
// 남아 다음 수집이 삭제로 적지 않는다.
TEST(PrefabInstance_RestoreKeepsLostNodes) {
    InstanceScene scene(22, WorldKind::Editor);
    REQUIRE(scene.Ready());
    const ObjectHandle authored[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>()};
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(BeginSet(*archetype, set));
    REQUIRE(AddRootActor(set, GeneratedType<SaveActor>::Id(), AddedNode));
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.overrides = &set;
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    const ObjectHandle kept = spawned.Value().actors[0];

    RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
    REQUIRE(removed.Remove(spawned.Value().instance));
    // 둘째 루트와 추가 Actor를 만들지 않는다. 이름 없는 Actor는 잡아 둔 슬롯을 차례대로 받으므로
    // (ConstructionContext::ReviveFrom) 빠지는 것은 끝에서부터다.
    REQUIRE(removed.rootNodes.Size() == 3);
    Array<uint8> skip(scene.allocator);
    REQUIRE(skip.TryResize(removed.nodes.Size()));
    skip[removed.rootNodes[1]] = 1;
    skip[removed.rootNodes[2]] = 1;
    Array<RootRef<Object>> held(scene.allocator);
    REQUIRE(removed.Revive(held, skip.View()));
    REQUIRE(held.Size() == 1);
    auto restored = scene.prefabs->RestoreInstance(removed.state, held.View());
    REQUIRE(restored);

    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(restored.Value());
    REQUIRE(record != nullptr);
    REQUIRE(record->actors.Size() == 1);
    CHECK(record->actors[0] == kept && record->liveActors == 1);
    REQUIRE(record->lostNodes.Size() == 1);
    CHECK(record->lostNodes[0] == archetype->Roots()[1]);
    CHECK(record->nodes[archetype->Roots()[1]].IsNull());
    CHECK(record->nodes[archetype->Roots()[0]] == kept);
    CHECK(record->added[0].handle.IsNull());
    REQUIRE(record->unapplied.Size() == 1);
    CHECK(record->unapplied[0] == (PrefabOverrideEntryRef{PrefabOverrideEntryKind::Added, 0}));
    CHECK(!record->unappliedIncomplete);
}

// 없애기의 거부는 아무것도 바꾸지 않는다: 낡은 id, 비지 않은 hold, 게임 World.
TEST(PrefabInstance_RemoveRefusals) {
    InstanceScene scene(23, WorldKind::Editor);
    REQUIRE(scene.Ready());
    const ObjectHandle authored[] = {scene.Author<SaveActor>()};
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    auto first = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    auto second = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(SecondInstance));
    REQUIRE(first && second);
    RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
    REQUIRE(removed.Remove(first.Value().instance));

    PrefabRemovedInstance other(scene.allocator);
    ObjectSlotHold hold;
    CHECK(scene.prefabs->RemoveInstance(first.Value().instance, hold, other).Error() ==
          ErrorCode::StaleHandle);
    CHECK(scene.prefabs->RemoveInstance(second.Value().instance, removed.hold, other).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(!other.record);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(second.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(record->liveActors == 1 && record->actors[0] == second.Value().actors[0]);
    CHECK(scene.prefabs->UsageCount() == 1);

    InstanceScene game(24);
    REQUIRE(game.Ready());
    const ObjectHandle gameAuthored[] = {game.Author<SaveActor>()};
    auto gameArchetype = game.Make(gameAuthored);
    REQUIRE(gameArchetype);
    auto running = SpawnPrefabArchetype(*game.prefabs, gameArchetype, game.Tracked(FirstInstance));
    REQUIRE(running);
    CHECK(game.prefabs->RemoveInstance(running.Value().instance, hold, other).Error() ==
          ErrorCode::Unsupported);
    CHECK(game.prefabs->FindInstance(running.Value().instance) != nullptr);
}

// 되살리기가 실패하면 만든 Actor를 없애고 상태는 그대로 남는다. 막던 것이 사라지면 같은 상태로
// 되살아난다: 같은 열쇠의 인스턴스, 순서가 다른 루트.
TEST(PrefabInstance_RestoreFailureCanBeRetried) {
    InstanceScene scene(25, WorldKind::Editor);
    REQUIRE(scene.Ready());
    World& world = *scene.target;
    const ObjectHandle authored[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>()};
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    REQUIRE(spawned);
    RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
    REQUIRE(removed.Remove(spawned.Value().instance));

    {
        PrefabRemovedInstance empty(scene.allocator);
        CHECK(scene.prefabs->RestoreInstance(empty, {}).Error() == ErrorCode::InvalidArgument);
    }

    auto intruder = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    REQUIRE(intruder);
    CHECK(removed.RestoreError() == ErrorCode::AlreadyExists);
    REQUIRE(removed.state.record);
    CHECK(removed.state.record->actors.Size() == 2);
    CHECK(scene.prefabs->InstanceCount() == 1);
    CHECK(scene.prefabs->FindInstance(intruder.Value().instance)->liveActors == 2);
    for (const ObjectHandle actor : intruder.Value().actors) {
        REQUIRE(world.DestroyActor(actor));
    }

    REQUIRE(removed.Clean());
    CHECK(scene.prefabs->InstanceCount() == 0 && scene.prefabs->UsageCount() == 0);

    {
        Array<RootRef<Object>> held(scene.allocator);
        REQUIRE(removed.Revive(held));
        REQUIRE(held.Size() == 2);
        RootRef<Object> first = Move(held[0]);
        held[0] = Move(held[1]);
        held[1] = Move(first);
        CHECK(scene.prefabs->RestoreInstance(removed.state, held.View()).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(removed.state.record && scene.prefabs->UsageCount() == 0);
    REQUIRE(removed.Clean());
    CHECK(removed.RestoreError() == ErrorCode::None);
    const PrefabInstanceId id = scene.prefabs->FindInstanceByGuid(FirstInstance);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->liveActors == 2 && record->actors[0] == spawned.Value().actors[0]);
}

// 등록 도중 Actor가 사라지면 인스턴스 전체가 되살아나지 않는다. 열쇠는 바로 비고, 정리 뒤에 장부가
// 맞으며, 같은 상태로 다시 되살릴 수 있다.
TEST(PrefabInstance_RestoreSurvivesFailedRegistration) {
    InstanceScene scene(26, WorldKind::Editor);
    REQUIRE(scene.Ready());
    const ObjectHandle authored[] = {scene.Author<PlacedActor>(), scene.Author<PlacedActor>()};
    auto archetype = scene.Make(authored);
    REQUIRE(archetype);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    auto neighbor = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(SecondInstance));
    REQUIRE(spawned && neighbor);
    RemovedScene removed(scene.allocator, *scene.target, *scene.prefabs, scene.types);
    REQUIRE(removed.Remove(spawned.Value().instance));

    FailingRegistration failing{*scene.target, 1};
    {
        const RegisterHookScope hook(failing);
        CHECK(removed.RestoreError() == ErrorCode::DependencyFailed);
    }

    CHECK(failing.left == 0);
    REQUIRE(removed.state.record);
    CHECK(removed.state.record->actors.Size() == 2);
    CHECK(removed.state.record->instanceGuid == FirstInstance);
    CHECK(!scene.prefabs->FindInstanceByGuid(FirstInstance).IsValid());
    REQUIRE(removed.Clean());
    CHECK(scene.prefabs->InstanceCount() == 1 && scene.prefabs->UsageCount() == 1);

    CHECK(removed.RestoreError() == ErrorCode::None);
    const PrefabInstanceId id = scene.prefabs->FindInstanceByGuid(FirstInstance);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->liveActors == 2);
    for (usize index = 0; index < record->actors.Size(); ++index) {
        CHECK(record->actors[index] == spawned.Value().actors[index]);
        CHECK(scene.prefabs->InstanceOf(record->actors[index]) == id);
    }

    CHECK(scene.prefabs->FindInstance(neighbor.Value().instance)->liveActors == 2);
}

} // namespace prefab_instance_removal_tests_file
