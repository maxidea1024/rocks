#include <AssetRuntime/AssetDiagnosticCode.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <TestSupport/Test.h>
#include "PrefabOverrideTestScene.h"

// PF4 시험 빈틈(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.3절): 지운 노드를 가리키는 원형 값과
// null·빈 값의 수집 판정, 수집 → spawn 왕복의 고정점, 깊은 추가 노드 사슬, 지운 추가 Actor를
// 가리키는 SoftEntityId.
namespace rocks::prefab_override_test::roundtrip_file {

namespace {

// 시험 값이다.
constexpr int32 TripValue = 40;
constexpr int32 TripMoverValue = 41;
constexpr int32 TripComponentTotal = 5;
constexpr uint32 TripMarker = 7;
constexpr uint32 TripScoreKey = 3;
constexpr int32 TripScore = 30;
constexpr int32 TripNote = 9;
constexpr int32 TripDeepNote = 11;
// 인스턴스가 SoftEntityId에 넣은 임의 값이다.
constexpr Guid TripStrayEntity{0x50524554, 7};
// 추가 노드 NodeGuid다(편집 세션이 기억하는 값).
constexpr Guid TripComponentNode{0x50525450, 1};
constexpr Guid TripMoverNode{0x50525450, 2};
constexpr Guid TripNoteNode{0x50525450, 3};
constexpr Guid TripDeepNode{0x50525450, 4};

// archetype의 node 원형 노드 위치다(없으면 CHECK 실패 + 0).
usize IndexOf(const PrefabArchetype& archetype, const Guid& node) noexcept {
    const uint32 address = CollectScene::AddressOf(archetype, node);
    CHECK(address != 0);
    return address == 0 ? 0 : address - 1;
}

// set.added에서 type의 첫 위치다(없으면 CHECK 실패 + 크기).
usize AddedIndexOf(const PrefabOverrideSet& set, TypeId type, usize from = 0) noexcept {
    for (usize index = from; index < set.added.Size(); ++index) {
        if (set.added[index].type == type) {
            return index;
        }
    }

    CHECK(false);
    return set.added.Size();
}

// set에서 address 노드의 field로 시작하는 값 항목 수다.
usize ValuesAt(const PrefabOverrideSet& set, uint32 address, const Guid& field) noexcept {
    usize count = 0;
    for (const PrefabValueOverride& value : set.values) {
        count +=
            value.address == address && !value.path.IsEmpty() && value.path[0] == field ? 1 : 0;
    }

    return count;
}

// 수집 → spawn(added 대응) → 수집 한 바퀴다.
Result<void> RoundTrip(CollectScene& scene, const SharedPtr<const PrefabArchetype>& archetype,
                       const PrefabOverrideSet& set, Array<ObjectHandle>& nodes,
                       Array<PrefabSpawnedNode>& added, PrefabOverrideSet& out) noexcept {
    auto spawned = scene.Spawn(archetype, nodes, &set, {}, &added);
    if (!spawned) {
        return Result<void>::Failure(spawned.Error());
    }

    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.added = added.View();
    return CollectPrefabOverrides(*scene.prefabs, *archetype, input, out, &scene.issues);
}

} // namespace

// 원형 값이 지운 노드를 가리키면(참조 번호·Actor NodeGuid) 인스턴스의 null·빈 값과 같다 — 되돌리기·
// spawn이 쓰는 값이다. 지운 노드를 아직 가리키는 인스턴스 참조(같은 프레임 파괴 요청)도 0으로
// 인코딩되어 같다. 다른 살아 있는 노드·임의 Entity 값은 기록한다.
TEST(PrefabOverride_RemovedTargetEqualsNull) {
    CollectScene scene(201);
    REQUIRE(scene.ready);
    const ObjectHandle doomed = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle kept = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle cleared = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle moved = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle emptied = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle stray = scene.Author<world_fixture::SaveActor>();
    const Guid doomedNode = scene.NodeOf(doomed);
    const ObjectHandle holders[] = {kept, cleared, moved};
    for (const ObjectHandle holder : holders) {
        REQUIRE(scene.source->With<world_fixture::PrefabOverrideActor>(
            holder, [&](world_fixture::PrefabOverrideActor& value) noexcept {
                return scene.source->Objects().SetReference(scene.source->Access(), holder,
                                                            value.partner, doomed);
            }));
    }

    const ObjectHandle pointers[] = {emptied, stray};
    for (const ObjectHandle pointer : pointers) {
        REQUIRE(scene.source->With<world_fixture::SaveActor>(
            pointer,
            [&](world_fixture::SaveActor& value) noexcept { value.target.entity = doomedNode; }));
    }

    const ObjectHandle roots[] = {doomed, kept, cleared, moved, emptied, stray};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    auto instance = [&](ObjectHandle authored) noexcept {
        return nodes[IndexOf(*archetype, scene.NodeOf(authored))];
    };

    const ObjectHandle clearedInstance = instance(cleared);
    const ObjectHandle movedInstance = instance(moved);
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        clearedInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            return scene.target->Objects().SetReference(scene.target->Access(), clearedInstance,
                                                        value.partner, ObjectHandle{});
        }));
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        movedInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            return scene.target->Objects().SetReference(scene.target->Access(), movedInstance,
                                                        value.partner, movedInstance);
        }));
    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        instance(emptied),
        [](world_fixture::SaveActor& value) noexcept { value.target.entity = Guid{}; }));
    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        instance(stray),
        [](world_fixture::SaveActor& value) noexcept { value.target.entity = TripStrayEntity; }));
    REQUIRE(scene.target->DestroyActor(instance(doomed)));

    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    REQUIRE(set.removed.Size() == 1);
    CHECK(set.removed[0] == CollectScene::AddressOf(*archetype, doomedNode));
    // 기록: moved의 partner(살아 있는 다른 노드), stray의 target(임의 Entity)뿐이다.
    const Guid partnerField = FieldOf<world_fixture::PrefabOverrideActor>("partner");
    const Guid targetField = FieldOf<world_fixture::SaveActor>("target");
    CHECK(set.values.Size() == 2);
    CHECK(ValuesAt(set, CollectScene::AddressOf(*archetype, scene.NodeOf(moved)), partnerField) ==
          1);
    CHECK(ValuesAt(set, CollectScene::AddressOf(*archetype, scene.NodeOf(stray)), targetField) ==
          1);
    CHECK(ValuesAt(set, CollectScene::AddressOf(*archetype, scene.NodeOf(kept)), partnerField) ==
          0);
    CHECK(ValuesAt(set, CollectScene::AddressOf(*archetype, scene.NodeOf(cleared)), partnerField) ==
          0);
    CHECK(ValuesAt(set, CollectScene::AddressOf(*archetype, scene.NodeOf(emptied)), targetField) ==
          0);
    // 지운 노드를 아직 가리키는 kept는 인코딩이 0으로 쓰고 진단한다.
    bool reported = false;
    for (const PrefabOverrideIssue& issue : scene.issues) {
        reported = reported || (issue.code == AssetDiagnosticCode::PrefabReferenceToRemovedNode &&
                                issue.node == scene.NodeOf(kept));
    }

    CHECK(reported);
}

// 수집 → spawn → 수집 → spawn → 수집이 같은 집합이다(고정점): 값·key 추가(Set·Map)·원형 Actor에
// 더한 Component·추가 Actor와 그것을 가리키는 참조·삭제가 섞인다.
TEST(PrefabOverride_CollectSpawnCollectThirdRoundTrip) {
    CollectScene scene(202);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle doomed = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle roots[] = {holder, doomed};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle holderInstance = nodes[IndexOf(*archetype, scene.NodeOf(holder))];
    auto component =
        scene.target->AddComponent<world_fixture::PrefabEventComponent>(holderInstance);
    REQUIRE(component);
    REQUIRE(scene.target->With<world_fixture::PrefabEventComponent>(
        component.Value(), [](world_fixture::PrefabEventComponent& value) noexcept {
            value.total = TripComponentTotal;
        }));
    const ObjectHandle mover = scene.Outside<world_fixture::PrefabOverrideActor>();
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        mover,
        [](world_fixture::PrefabOverrideActor& value) noexcept { value.value = TripMoverValue; }));
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideActor>(
        holderInstance, [&](world_fixture::PrefabOverrideActor& value) noexcept {
            value.value = TripValue;
            if (!value.markers.Add(TripMarker) ||
                !value.scores.InsertOrAssign(TripScoreKey, TripScore)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return scene.target->Objects().SetReference(scene.target->Access(), holderInstance,
                                                        value.partner, mover);
        }));
    REQUIRE(scene.target->DestroyActor(nodes[IndexOf(*archetype, scene.NodeOf(doomed))]));
    AddedGuids guids;
    guids.Add(component.Value(), TripComponentNode);
    guids.Add(mover, TripMoverNode);
    const ObjectHandle addedRoots[] = {mover};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet first(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, first, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    CHECK(first.removed.Size() == 1);
    CHECK(first.added.Size() == 2);
    CHECK(!first.values.IsEmpty());
    CHECK(first.keys.Size() == 2);

    Array<ObjectHandle> secondNodes(scene.allocator);
    Array<PrefabSpawnedNode> secondAdded(scene.allocator);
    PrefabOverrideSet second(scene.allocator);
    REQUIRE(RoundTrip(scene, archetype, first, secondNodes, secondAdded, second));
    CHECK(scene.spawnIssues.IsEmpty());
    CHECK(scene.issues.IsEmpty());
    CHECK(SameSets(first, second));
    Array<ObjectHandle> thirdNodes(scene.allocator);
    Array<PrefabSpawnedNode> thirdAdded(scene.allocator);
    PrefabOverrideSet third(scene.allocator);
    REQUIRE(RoundTrip(scene, archetype, second, thirdNodes, thirdAdded, third));
    CHECK(scene.spawnIssues.IsEmpty());
    CHECK(scene.issues.IsEmpty());
    CHECK(SameSets(second, third));
}

// 추가 Actor → 추가 Component → Object 노드 → 그 아래 Object 노드(깊이 4)의 사슬을 수집하고
// spawn이 같은 사슬(Outer·값)을 만들며 다시 수집하면 같은 집합이다.
TEST(PrefabOverride_AddedDeepChainRoundTrip) {
    CollectScene scene(203);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle roots[] = {holder};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle mover = scene.Outside<world_fixture::PrefabOverrideActor>();
    auto component = scene.target->AddComponent<world_fixture::PrefabEventComponent>(mover);
    REQUIRE(component);
    ObjectRegistry& objects = scene.target->Objects();
    const TypeId noteType = GeneratedType<world_fixture::PrefabOverrideNote>::Id();
    auto note = objects.NewObject<world_fixture::PrefabOverrideNote>(
        scene.target->Access(), noteType, component.Value(), "Note");
    REQUIRE(note);
    auto deep = objects.NewObject<world_fixture::PrefabOverrideNote>(
        scene.target->Access(), noteType, note.Value().Handle(), "Deep");
    REQUIRE(deep);
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideNote>(
        note.Value().Handle(),
        [](world_fixture::PrefabOverrideNote& value) noexcept { value.note = TripNote; }));
    REQUIRE(scene.target->With<world_fixture::PrefabOverrideNote>(
        deep.Value().Handle(),
        [](world_fixture::PrefabOverrideNote& value) noexcept { value.note = TripDeepNote; }));
    AddedGuids guids;
    guids.Add(mover, TripMoverNode);
    guids.Add(component.Value(), TripComponentNode);
    guids.Add(note.Value().Handle(), TripNoteNode);
    guids.Add(deep.Value().Handle(), TripDeepNode);
    const ObjectHandle addedRoots[] = {mover};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
    CHECK(scene.issues.IsEmpty());
    // 사슬: 부모 주소는 앞 노드의 주소다(추가 노드 주소 = 원형 노드 수 + 위치 + 1).
    const uint32 base = set.archetypeNodes;
    const usize moverIndex =
        AddedIndexOf(set, GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    const usize componentIndex =
        AddedIndexOf(set, GeneratedType<world_fixture::PrefabEventComponent>::Id());
    const usize noteIndex = AddedIndexOf(set, noteType);
    const usize deepIndex = AddedIndexOf(set, noteType, noteIndex + 1);
    REQUIRE(deepIndex < set.added.Size());
    CHECK(set.added[moverIndex].parent == 0);
    CHECK(set.added[componentIndex].parent == base + moverIndex + 1);
    CHECK(set.added[noteIndex].parent == base + componentIndex + 1);
    CHECK(set.added[deepIndex].parent == base + noteIndex + 1);
    CHECK(set.addresses[base + noteIndex].node == TripNoteNode);
    CHECK(set.addresses[base + deepIndex].node == TripDeepNode);

    Array<ObjectHandle> again(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(RoundTrip(scene, archetype, set, again, added, repeat));
    CHECK(scene.spawnIssues.IsEmpty());
    CHECK(SameSets(set, repeat));
    REQUIRE(added.Size() == set.added.Size());
    auto deepValue = scene.target->With<world_fixture::PrefabOverrideNote>(
        added[deepIndex].handle,
        [](world_fixture::PrefabOverrideNote& value) noexcept { return value.note; });
    REQUIRE(deepValue);
    CHECK(deepValue.Value() == TripDeepNote);
    auto outer = objects.GetOuter(scene.target->Access(), added[deepIndex].handle);
    REQUIRE(outer);
    CHECK(outer.Value() == added[noteIndex].handle);
}

// 추가 Actor를 가리키는 SoftEntityId: 추가 Actor가 있으면 NodeGuid로 기록하고, 그 Actor를 지운 뒤
// 수집하면 SoftEntityId 표에 없어 지금 값(그 Actor의 entityGuid)이 그대로 기록된다(13.7.2절 —
// 원형 밖 Entity를 가리키는 값과 같다). 다시 spawn해도 그 값은 바뀌지 않는다.
TEST(PrefabOverride_SoftEntityIdToRemovedAddedActor) {
    CollectScene scene(204);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle roots[] = {pointer};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle pointerInstance = nodes[IndexOf(*archetype, scene.NodeOf(pointer))];
    const ObjectHandle mover = scene.Outside<world_fixture::PrefabOverrideActor>();
    auto moverEntity = scene.target->With<Actor>(
        mover, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(moverEntity);
    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        pointerInstance, [&](world_fixture::SaveActor& value) noexcept {
            value.target.entity = moverEntity.Value();
        }));
    AddedGuids guids;
    guids.Add(mover, TripMoverNode);
    const ObjectHandle addedRoots[] = {mover};
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.addedRoots = addedRoots;
    input.guids = guids.Guids();
    const uint32 pointerAddress = CollectScene::AddressOf(*archetype, scene.NodeOf(pointer));
    auto entityOf = [&](const PrefabOverrideSet& set) noexcept {
        for (const PrefabValueOverride& value : set.values) {
            if (value.address == pointerAddress && value.payload.Size() == sizeof(Guid)) {
                Guid guid;
                for (usize index = 0; index < sizeof(Guid); ++index) {
                    reinterpret_cast<uint8*>(&guid)[index] = value.payload[index];
                }

                return guid;
            }
        }

        CHECK(false);
        return Guid{};
    };

    PrefabOverrideSet present(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, present, &scene.issues));
    CHECK(present.added.Size() == 1);
    CHECK(entityOf(present) == TripMoverNode);
    // 추가 Actor를 지운다(같은 프레임 파괴 요청 — 수집은 모으지 않는다).
    REQUIRE(scene.target->DestroyActor(mover));
    PrefabOverrideSet gone(scene.allocator);
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, gone, &scene.issues));
    CHECK(gone.added.IsEmpty());
    CHECK(entityOf(gone) == moverEntity.Value());
    Array<ObjectHandle> again(scene.allocator);
    auto respawned = scene.Spawn(archetype, again, &gone);
    REQUIRE(respawned);
    auto kept = scene.target->With<world_fixture::SaveActor>(
        again[IndexOf(*archetype, scene.NodeOf(pointer))],
        [](world_fixture::SaveActor& value) noexcept { return value.target.entity; });
    REQUIRE(kept);
    CHECK(kept.Value() == moverEntity.Value());
}

} // namespace rocks::prefab_override_test::roundtrip_file
