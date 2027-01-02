#include "PrefabInstanceTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
// 추적 프리팹 인스턴스 장부 시험이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.5절 PF5c): 추적
// spawn의 항목·노드 조회·Actor 소속, 마지막 Actor와 함께 사라지는 항목·낡은 id, hook 구간 실패,
// override 집합 깊은 사본, 앵커(14.6절 PF5d2 — 최상위 root relative 보존·비균일 scale·배치 이동).
// 일괄 spawn의 추적은 PrefabEditor 시험(PrefabSpawnLeaseTests)이다.
using namespace rocks;
using namespace rocks::prefab_instance_test_support;
using world_fixture::SaveActor;
using world_fixture::SubobjectActor;

namespace prefab_instance_tests_file {

// 추적 spawn(삭제 노드·추가 노드 override): id·항목 필드(Guid·에셋·해석 키·원점·override 사본·노드
// 대응표·Actor), FindPrefabNode(원형 노드·추가 노드·지운 노드 NotFound·모르는 Guid NotFound),
// InstanceOf·FindInstanceByGuid. 추적하지 않는 spawn은 항목이 없고 그 id 조회는 Unsupported다.
TEST(PrefabInstance_TrackedRecordAndFindNode) {
    InstanceScene scene(1);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>(),
                                  scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid keptNode = RootNode(*archetype, 0);
    const Guid removedNode = RootNode(*archetype, 1);
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(BeginSet(*archetype, set));
    REQUIRE(set.removed.TryPushBack(archetype->Roots()[1] + 1));
    REQUIRE(AddRootActor(set, GeneratedType<SaveActor>::Id(), AddedNode));
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.overrides = &set;
    params.transform.translation = Vec3d(SpawnX, 0, 0);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    const PrefabSpawnResult& result = spawned.Value();
    REQUIRE(result.actors.Size() == 3);
    const PrefabInstanceId id = result.instance;
    CHECK(id.IsValid());
    CHECK(scene.prefabs->InstanceCount() == 1);

    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->instanceGuid == FirstInstance);
    CHECK(record->asset == InstanceAsset);
    CHECK(record->resolvedRevision == archetype->ResolvedRevision());
    CHECK(record->archetype.Get() == archetype.Get());
    CHECK(record->level == scene.target->PersistentLevel());
    CHECK(record->transform.translation.x == SpawnX);
    CHECK(record->attachParent.IsNull());
    // override 사본: 같은 내용, 다른 저장소.
    CHECK(record->overrides.addresses.Size() == set.addresses.Size());
    CHECK(record->overrides.archetypeNodes == set.archetypeNodes);
    REQUIRE(record->overrides.removed.Size() == 1);
    CHECK(record->overrides.removed[0] == set.removed[0]);
    REQUIRE(record->overrides.added.Size() == 1);
    CHECK(record->overrides.added[0].type == GeneratedType<SaveActor>::Id());
    CHECK(record->overrides.addresses.Data() != set.addresses.Data());
    // 노드 대응표: 원형 노드 순서, 지운 노드는 null.
    REQUIRE(record->nodes.Size() == archetype->NodeInfo().Size());
    CHECK(record->nodes[archetype->Roots()[0]] == result.actors[0]);
    CHECK(record->nodes[archetype->Roots()[1]].IsNull());
    CHECK(record->nodes[archetype->Roots()[2]] == result.actors[1]);
    REQUIRE(record->added.Size() == 1);
    CHECK(record->added[0].node == AddedNode);
    CHECK(record->added[0].handle == result.actors[2]);
    REQUIRE(record->actors.Size() == 3);
    for (usize index = 0; index < result.actors.Size(); ++index) {
        CHECK(record->actors[index] == result.actors[index]);
    }

    CHECK(record->liveActors == 3);

    auto kept = FindPrefabNode(*scene.prefabs, id, keptNode);
    CHECK(kept && kept.Value() == result.actors[0]);
    auto added = FindPrefabNode(*scene.prefabs, id, AddedNode);
    CHECK(added && added.Value() == result.actors[2]);
    CHECK(FindPrefabNode(*scene.prefabs, id, removedNode).Error() == ErrorCode::NotFound);
    CHECK(FindPrefabNode(*scene.prefabs, id, UnknownNode).Error() == ErrorCode::NotFound);
    for (const ObjectHandle actor : result.actors) {
        CHECK(scene.prefabs->InstanceOf(actor) == id);
        CHECK(scene.target->GetActorLedgerInstance(actor) == id.slot);
    }

    CHECK(scene.prefabs->FindInstanceByGuid(FirstInstance) == id);
    CHECK(!scene.prefabs->FindInstanceByGuid(SecondInstance).IsValid());

    // 추적하지 않는 spawn: 항목·Actor 둘째 칸 없음.
    SpawnPrefabParams untracked = scene.Tracked(SecondInstance);
    untracked.tracked = false;
    auto plain = SpawnPrefabArchetype(*scene.prefabs, archetype, untracked);
    REQUIRE(plain);
    CHECK(!plain.Value().instance.IsValid());
    CHECK(!scene.prefabs->InstanceOf(plain.Value().actors[0]).IsValid());
    CHECK(scene.target->GetActorLedgerInstance(plain.Value().actors[0]) == 0);
    CHECK(FindPrefabNode(*scene.prefabs, plain.Value().instance, keptNode).Error() ==
          ErrorCode::Unsupported);
    CHECK(scene.prefabs->InstanceCount() == 1);
}

// 항목 수명: 첫 루트가 사라져도 남은 Actor로 항목이 살아 같은 instanceGuid의 추적 spawn은
// AlreadyExists다. 파괴 요청한 노드 조회는 Destroyed, 마지막 Actor 정리 뒤 항목이 없고 옛 id는
// 낡는다(StaleHandle). 자리를 다시 써도 옛 id는 찾지 못한다.
TEST(PrefabInstance_RecordRemovedWithLastActor) {
    InstanceScene scene(2);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SaveActor>(), scene.Author<SaveActor>()};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid firstNode = RootNode(*archetype, 0);
    const Guid secondNode = RootNode(*archetype, 1);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance));
    REQUIRE(spawned);
    const PrefabInstanceId id = spawned.Value().instance;
    REQUIRE(spawned.Value().actors.Size() == 2);
    const ObjectHandle first = spawned.Value().actors[0];
    const ObjectHandle second = spawned.Value().actors[1];
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->overrides.addresses.IsEmpty());

    REQUIRE(scene.target->DestroyActor(first));
    CHECK(FindPrefabNode(*scene.prefabs, id, firstNode).Error() == ErrorCode::Destroyed);
    REQUIRE(scene.Frame());
    record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(record->liveActors == 1);
    const ErrorCode gone = FindPrefabNode(*scene.prefabs, id, firstNode).Error();
    CHECK((gone == ErrorCode::Destroyed || gone == ErrorCode::StaleHandle));
    auto alive = FindPrefabNode(*scene.prefabs, id, secondNode);
    CHECK(alive && alive.Value() == second);
    // 첫 루트 Entity ID는 비었지만 추적 항목이 Guid를 쥔다.
    CHECK(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance)).Error() ==
          ErrorCode::AlreadyExists);
    CHECK(scene.prefabs->InstanceCount() == 1);

    REQUIRE(scene.target->DestroyActor(second));
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->FindInstance(id) == nullptr);
    CHECK(scene.prefabs->InstanceCount() == 0);
    CHECK(!scene.prefabs->FindInstanceByGuid(FirstInstance).IsValid());
    CHECK(FindPrefabNode(*scene.prefabs, id, secondNode).Error() == ErrorCode::StaleHandle);

    auto again = SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(SecondInstance));
    REQUIRE(again);
    const PrefabInstanceId reused = again.Value().instance;
    CHECK(reused.slot == id.slot);
    CHECK(reused.generation != id.generation);
    CHECK(scene.prefabs->FindInstance(id) == nullptr);
    CHECK(scene.prefabs->FindInstance(reused) != nullptr);
    CHECK(FindPrefabNode(*scene.prefabs, id, firstNode).Error() == ErrorCode::StaleHandle);
    // 항목이 사라진 Guid는 다시 추적할 수 있다.
    CHECK(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(FirstInstance)));
    CHECK(scene.prefabs->InstanceCount() == 2);
}

// hook 구간이 실패한 추적 spawn은 InvalidArgument이고, Actor 정리가 항목을 지운다.
TEST(PrefabInstance_HookFailureDropsRecord) {
    InstanceScene scene(3);
    REQUIRE(scene.Ready());
    const ObjectHandle good = scene.Author<PrefabHookActor>();
    const ObjectHandle bad = scene.Author<PrefabHookActor>();
    REQUIRE(scene.source->With<PrefabHookActor>(
        bad, [](PrefabHookActor& value) noexcept { value.failAwake = true; }));
    const ObjectHandle roots[] = {good, bad};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    CHECK(SpawnPrefabArchetype(*scene.prefabs, archetype, scene.Tracked(ThirdInstance)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(scene.Frame());
    CHECK(scene.prefabs->InstanceCount() == 0);
    CHECK(!scene.prefabs->FindInstanceByGuid(ThirdInstance).IsValid());
    CHECK(scene.prefabs->UsageCount() == 0);
}

// CopyPrefabOverrideSet: 깊은 사본이다(원본을 바꿔도 사본 그대로), out은 먼저 비운다, 같은 객체는
// InvalidArgument다.
TEST(PrefabInstance_CopyOverrideSetIsDeep) {
    SystemAllocator allocator;
    PrefabOverrideSet set(allocator);
    PrefabNodeAddress address(allocator);
    address.node = AddedNode;
    REQUIRE(set.addresses.TryPushBack(Move(address)));
    set.archetypeNodes = 1;
    PrefabValueOverride value(allocator);
    value.address = 1;
    value.wireType = 3;
    REQUIRE(value.path.TryPushBack(UnknownNode));
    REQUIRE(value.payload.TryPushBack(uint8{7}));
    REQUIRE(set.values.TryPushBack(Move(value)));
    PrefabKeyOverride key(allocator);
    key.address = 1;
    key.keyKind = 5;
    key.removed = true;
    REQUIRE(key.path.TryPushBack(UnknownNode));
    REQUIRE(key.key.TryPushBack(uint8{9}));
    REQUIRE(set.keys.TryPushBack(Move(key)));
    PrefabAddedNode added(allocator);
    added.parent = 1;
    added.type = FirstInstance;
    added.schemaVersion = 4;
    REQUIRE(added.record.TryPushBack(uint8{11}));
    REQUIRE(set.added.TryPushBack(Move(added)));
    REQUIRE(set.removed.TryPushBack(1u));
    REQUIRE(set.typeVersions.TryPushBack(PrefabTypeVersion{FirstInstance, 2}));

    PrefabOverrideSet copy(allocator);
    REQUIRE(copy.removed.TryPushBack(99u));
    REQUIRE(CopyPrefabOverrideSet(set, copy));
    REQUIRE(copy.addresses.Size() == 1);
    CHECK(copy.addresses[0].node == AddedNode);
    CHECK(copy.archetypeNodes == 1);
    REQUIRE(copy.values.Size() == 1);
    CHECK(copy.values[0].address == 1);
    CHECK(copy.values[0].wireType == 3);
    REQUIRE(copy.values[0].path.Size() == 1);
    CHECK(copy.values[0].path[0] == UnknownNode);
    REQUIRE(copy.values[0].payload.Size() == 1);
    REQUIRE(copy.keys.Size() == 1);
    CHECK(copy.keys[0].keyKind == 5);
    CHECK(copy.keys[0].removed);
    REQUIRE(copy.keys[0].key.Size() == 1);
    CHECK(copy.keys[0].key[0] == 9);
    REQUIRE(copy.added.Size() == 1);
    CHECK(copy.added[0].parent == 1);
    CHECK(copy.added[0].type == FirstInstance);
    CHECK(copy.added[0].schemaVersion == 4);
    REQUIRE(copy.added[0].record.Size() == 1);
    REQUIRE(copy.removed.Size() == 1);
    CHECK(copy.removed[0] == 1);
    REQUIRE(copy.typeVersions.Size() == 1);
    CHECK(copy.typeVersions[0].version == 2);

    set.values[0].payload[0] = 8;
    set.added[0].record[0] = 12;
    set.addresses[0].node = UnknownNode;
    CHECK(copy.values[0].payload[0] == 7);
    CHECK(copy.added[0].record[0] == 11);
    CHECK(copy.addresses[0].node == AddedNode);
    CHECK(CopyPrefabOverrideSet(copy, copy).Error() == ErrorCode::InvalidArgument);
}

// 앵커(14.6절): 추적 spawn의 최상위 root relative는 원형 값 그대로(byte)이고 원점은 앵커다. 월드
// 위치는 인스턴스 Transform을 반영하고, 배치 이동(SetPrefabInstanceTransform)은 앵커와 항목을
// 바꾼다. 추적하지 않는 spawn은 relative에 굽고 앵커가 없다.
TEST(PrefabAnchor_RootRelativeStaysByteEqual) {
    InstanceScene scene(5);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectActor>();
    Transform relative;
    relative.translation = Vec3d(RootX, 0, 0);
    REQUIRE(PlaceSourceRoot(scene, actor, relative));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.transform.translation = Vec3d(SpawnX, 0, 0);
    params.transform.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    const ObjectHandle root = RootOf(*scene.target, spawned.Value().actors[0]);
    REQUIRE(!root.IsNull());
    CHECK(SameTransform(RelativeOf(*scene.target, root), relative));
    auto anchor = scene.target->GetComponentAnchor(root);
    REQUIRE(anchor);
    CHECK(SameTransform(anchor.Value(), params.transform));
    // (10, 0, 0) → yaw 90 (0, 10, 0) → + (100, 0, 0).
    const Vec3d placed = WorldMatrixOf(*scene.target, root).GetTranslation();
    CHECK((Near(placed.x, SpawnX) && Near(placed.y, RootX) && Near(placed.z, 0)));

    Transform moved;
    moved.translation = Vec3d(0, 0, MovedZ);
    REQUIRE(SetPrefabInstanceTransform(*scene.prefabs, spawned.Value().instance, moved));
    const Vec3d after = WorldMatrixOf(*scene.target, root).GetTranslation();
    CHECK((Near(after.x, RootX) && Near(after.y, 0) && Near(after.z, MovedZ)));
    CHECK(SameTransform(RelativeOf(*scene.target, root), relative));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(spawned.Value().instance);
    REQUIRE(record != nullptr);
    CHECK(SameTransform(record->transform, moved));

    SpawnPrefabParams untracked = scene.Tracked(SecondInstance);
    untracked.tracked = false;
    untracked.transform = params.transform;
    auto baked = SpawnPrefabArchetype(*scene.prefabs, archetype, untracked);
    REQUIRE(baked);
    const ObjectHandle bakedRoot = RootOf(*scene.target, baked.Value().actors[0]);
    CHECK(!SameTransform(RelativeOf(*scene.target, bakedRoot), relative));
    CHECK(scene.target->GetComponentAnchor(bakedRoot).Error() == ErrorCode::NotFound);
}

// 회전한 최상위 root를 비균일 scale로 놓기: 추적(앵커)은 성공하고 월드 행렬 = 상대 × 인스턴스 TRS
// 행렬이다(shear 그대로). 추적하지 않으면 구움 shear라 Unsupported·PrefabTransformShear다.
TEST(PrefabAnchor_NonUniformScaleWithRotatedRoots) {
    InstanceScene scene(6);
    REQUIRE(scene.Ready());
    const ObjectHandle actor = scene.Author<SubobjectActor>();
    Transform relative;
    relative.translation = Vec3d(RootX, 0, 0);
    relative.rotation = Rotator<double>(0.0, 45.0, 0.0).ToQuaternion();
    REQUIRE(PlaceSourceRoot(scene, actor, relative));
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.transform.scale = Vec3d(1.0, 3.0, 1.0);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    const ObjectHandle root = RootOf(*scene.target, spawned.Value().actors[0]);
    const Mat4d expected = relative.ToMatrix() * params.transform.ToMatrix();
    const Mat4d actual = WorldMatrixOf(*scene.target, root);
    bool same = true;
    for (usize index = 0; index < 16; ++index) {
        same = same && Near(actual.m[index], expected.m[index]);
    }

    CHECK(same);
    CHECK(SameTransform(RelativeOf(*scene.target, root), relative));

    SpawnPrefabParams untracked = params;
    untracked.tracked = false;
    untracked.instanceGuid = SecondInstance;
    AssetDiagnostic failure;
    CHECK(
        SpawnPrefabArchetype(*scene.prefabs, archetype, untracked, {}, nullptr, &failure).Error() ==
        ErrorCode::Unsupported);
    CHECK(failure.code == AssetDiagnosticCode::PrefabTransformShear);
}

// SetPrefabInstanceTransform 오류: 무효 Transform InvalidArgument, 추적하지 않은 id Unsupported,
// root 하나의 Mobility 위반 InvalidArgument(먼저 검사해 아무것도 바뀌지 않음), 파괴 대기 root
// component는 건너뜀, 항목이 사라진 id StaleHandle.
TEST(PrefabAnchor_SetTransformErrorsAndRollback) {
    InstanceScene scene(7);
    REQUIRE(scene.Ready());
    const ObjectHandle roots[] = {scene.Author<SubobjectActor>(), scene.Author<SubobjectActor>()};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    SpawnPrefabParams params = scene.Tracked(FirstInstance);
    params.transform.translation = Vec3d(SpawnX, 0, 0);
    auto spawned = SpawnPrefabArchetype(*scene.prefabs, archetype, params);
    REQUIRE(spawned);
    REQUIRE(spawned.Value().actors.Size() == 2);
    const PrefabInstanceId id = spawned.Value().instance;
    const ObjectHandle first = RootOf(*scene.target, spawned.Value().actors[0]);
    const ObjectHandle second = RootOf(*scene.target, spawned.Value().actors[1]);
    Transform invalid;
    invalid.rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(SetPrefabInstanceTransform(*scene.prefabs, id, invalid).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(
        SetPrefabInstanceTransform(*scene.prefabs, PrefabInstanceId{}, params.transform).Error() ==
        ErrorCode::Unsupported);

    // 둘째 root가 Static이면(시작한 게임 World) 옮기지 못하고 첫 root도 바뀌지 않는다(먼저 검사).
    REQUIRE(scene.target->With<SceneComponent>(second, [](SceneComponent& value) noexcept {
        value.SetMobility(ComponentMobility::Static);
    }));
    Transform moved;
    moved.translation = Vec3d(0, 0, MovedZ);
    CHECK(SetPrefabInstanceTransform(*scene.prefabs, id, moved).Error() ==
          ErrorCode::InvalidArgument);
    auto kept = scene.target->GetComponentAnchor(first);
    REQUIRE(kept);
    CHECK(SameTransform(kept.Value(), params.transform));
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    REQUIRE(record != nullptr);
    CHECK(SameTransform(record->transform, params.transform));

    // 파괴 대기 root component(Actor는 살아 있음)는 건너뛰고 나머지 root를 옮긴다.
    REQUIRE(scene.target->DestroyComponent(second));
    REQUIRE(SetPrefabInstanceTransform(*scene.prefabs, id, moved));
    auto movedAnchor = scene.target->GetComponentAnchor(first);
    REQUIRE(movedAnchor);
    CHECK(SameTransform(movedAnchor.Value(), moved));
    CHECK(SameTransform(record->transform, moved));

    REQUIRE(scene.target->DestroyActor(spawned.Value().actors[0]));
    REQUIRE(scene.target->DestroyActor(spawned.Value().actors[1]));
    REQUIRE(scene.Frame());
    CHECK(SetPrefabInstanceTransform(*scene.prefabs, id, moved).Error() == ErrorCode::StaleHandle);
}

} // namespace prefab_instance_tests_file
