#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// 고아·검토 항목 옮기기 시험이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절·16.15절
// PF7a1b): spawn이 적용하지 못한 항목(추적 항목 unapplied)을 수집이 옛 주소째 다음 집합으로 옮기고,
// 노드가 돌아오면 다시 적용된다. 번호 다시 매기기(옮긴 원형 주소·옮긴 추가 노드·payload 참조),
// 평소 결과가 이기는 단위, 버전 충돌 버림, 다시 쓸 수 없는 검토 항목 버림, 되돌리기를 본다. "레벨
// 다시 열기"는 같은 길인 "저장한 집합으로 추적 spawn"으로 대신한다(16.15절).
namespace rocks::prefab_override_test::carry_file {

using world_fixture::PrefabEventComponent;
using world_fixture::PrefabOverrideActor;

namespace {

// 시험 값이다.
constexpr int32 CarriedValue = 7;
constexpr int32 OtherValue = 3;
constexpr int32 NewValue = 9;
constexpr int32 PointValue = 4;
constexpr int32 CarriedTotal = 5;
constexpr int32 InjectedTotal = 11;
// 추적 spawn마다 다른 인스턴스 Guid다.
constexpr Guid FirstInstance{0x43415252, 1};
constexpr Guid SecondInstance{0x43415252, 2};
constexpr Guid ThirdInstance{0x43415252, 3};
// 추가 노드 NodeGuid다.
constexpr Guid ComponentNode{0x43415243, 1};
constexpr Guid MovedNode{0x43415243, 2};
// 객체 Record 머리의 스키마 버전 위치다(ObjectRecordReferenceTests와 같다 — 머리 형식 고정).
constexpr usize HeaderVersionOffset = 28;
constexpr uint32 GuidWire = static_cast<uint32>(WireType::Guid);
constexpr usize GuidWireBytes = 16;

using Kind = PrefabOverrideEntryKind;

// 원형 Actor NodeGuid다(GuidLess 순 — 원형 노드 순서를 정해 번호 표가 항등이 아니게 한다).
constexpr Guid LowNode{0x4341524eull, 1};
constexpr Guid MiddleNode{0x4341524eull, 2};
constexpr Guid HighNode{0x4341524eull, 3};

// source World에 entityGuid(= 원형 NodeGuid)가 node인 PrefabOverrideActor를 만든다.
ObjectHandle AuthorAt(CollectScene& scene, Guid node) noexcept {
    SpawnParams params;
    params.level = scene.sourceLevel;
    params.entityGuid = node;
    auto actor = scene.source->SpawnActor<PrefabOverrideActor>(params);
    CHECK(actor);
    return actor ? actor.Value() : ObjectHandle{};
}

// archetype을 set으로 instance에 추적 spawn한다.
Result<PrefabSpawnResult> Track(CollectScene& scene,
                                const SharedPtr<const PrefabArchetype>& archetype,
                                Array<ObjectHandle>& nodes, const PrefabOverrideSet* set,
                                Guid instance, Array<PrefabSpawnedNode>* added = nullptr) noexcept {
    if (auto sized = nodes.TryResize(archetype->NodeInfo().Size()); !sized) {
        return Result<PrefabSpawnResult>::Failure(sized.Error());
    }

    SpawnPrefabParams params;
    params.level = scene.target->PersistentLevel();
    params.transform.translation = Vec3d(SpawnX, SpawnY, 0.0);
    params.overrides = set;
    params.issues = &scene.spawnIssues;
    params.tracked = true;
    params.instanceGuid = instance;
    return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View(), added);
}

// 추적 인스턴스 id를 CapturePrefabPlacement와 같은 입력(옮길 항목 포함)으로 수집한다.
Result<void> Carry(CollectScene& scene, PrefabInstanceId id, PrefabOverrideSet& out,
                   Span<const ObjectHandle> addedRoots = {}, const PrefabNodeGuids& guids = {},
                   Array<PrefabOverrideEntryRef>* carriedOut = nullptr) noexcept {
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    PrefabCollectInput input;
    input.instanceGuid = record->instanceGuid;
    input.nodes = record->nodes.View();
    input.added = record->added.View();
    input.addedRoots = addedRoots;
    input.guids = guids;
    input.spawned = &record->overrides;
    input.carried.set = &record->overrides;
    input.carried.entries = record->unapplied.View();
    input.carriedOut = carriedOut;
    return CollectPrefabOverrides(*scene.prefabs, *record->archetype, input, out, &scene.issues);
}

// 추가 노드를 함께 모으는 평소 수집이다.
Result<void> CollectWith(CollectScene& scene, const PrefabArchetype& archetype,
                         const PrefabSpawnResult& spawned, Span<const ObjectHandle> nodes,
                         PrefabOverrideSet& out, Span<const ObjectHandle> addedRoots,
                         const PrefabNodeGuids& guids) noexcept {
    PrefabCollectInput input;
    input.instanceGuid = spawned.instanceGuid;
    input.nodes = nodes;
    input.addedRoots = addedRoots;
    input.guids = guids;
    return CollectPrefabOverrides(*scene.prefabs, archetype, input, out, &scene.issues);
}

bool SetValue(World& world, ObjectHandle actor, int32 value) noexcept {
    return world
        .With<PrefabOverrideActor>(actor,
                                   [value](PrefabOverrideActor& node) noexcept {
                                       node.value = value;
                                       return true;
                                   })
        .IsOk();
}

int32 ValueOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& node) noexcept { return node.value; });
    CHECK(read);
    return read ? read.Value() : -1;
}

bool SetPartner(World& world, ObjectHandle actor, ObjectHandle partner) noexcept {
    return world
        .With<PrefabOverrideActor>(actor,
                                   [&](PrefabOverrideActor& node) noexcept {
                                       return world.Objects().SetReference(world.Access(), actor,
                                                                           node.partner, partner);
                                   })
        .IsOk();
}

ObjectHandle PartnerOf(World& world, ObjectHandle actor) noexcept {
    auto read = world.With<PrefabOverrideActor>(
        actor, [](PrefabOverrideActor& node) noexcept { return node.partner.Handle(); });
    CHECK(read);
    return read ? read.Value() : ObjectHandle{};
}

int32 TotalOf(World& world, ObjectHandle component) noexcept {
    auto read = world.With<PrefabEventComponent>(
        component, [](PrefabEventComponent& node) noexcept { return node.total; });
    CHECK(read);
    return read ? read.Value() : -1;
}

// set에서 빈 경로 주소 node의 번호다(없으면 0).
uint32 AddressIn(const PrefabOverrideSet& set, Guid node) noexcept {
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        if (set.addresses[index].instancePath.IsEmpty() && set.addresses[index].node == node) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

// set에서 node 주소의 path 값 항목이다(없으면 null).
const PrefabValueOverride* FindValue(const PrefabOverrideSet& set, Guid node,
                                     Span<const Guid> path) noexcept {
    const uint32 address = AddressIn(set, node);
    for (const PrefabValueOverride& value : set.values) {
        if (address != 0 && value.address == address && SameGuids(value.path, path)) {
            return &value;
        }
    }

    return nullptr;
}

// set에서 path 값 항목의 위치다(없으면 CHECK 실패 + 0).
uint32 ValueIndex(const PrefabOverrideSet& set, Guid node, Span<const Guid> path) noexcept {
    const PrefabValueOverride* found = FindValue(set, node, path);
    CHECK(found != nullptr);
    return found == nullptr ? 0 : static_cast<uint32>(found - set.values.Data());
}

// set에서 NodeGuid가 node인 추가 노드의 위치다(없으면 set.added.Size()).
usize AddedIndex(const PrefabOverrideSet& set, Guid node) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.addresses[set.archetypeNodes + index].node == node) {
            return index;
        }
    }

    return set.added.Size();
}

ObjectHandle AddedHandle(Span<const PrefabSpawnedNode> added, Guid node) noexcept {
    for (const PrefabSpawnedNode& entry : added) {
        if (entry.node == node) {
            return entry.handle;
        }
    }

    return ObjectHandle{};
}

bool HasIssue(Span<const PrefabOverrideIssue> issues, AssetDiagnosticCode code, Kind kind,
              Guid node) noexcept {
    for (const PrefabOverrideIssue& issue : issues) {
        if (issue.code == code && issue.kind == kind && issue.node == node) {
            return true;
        }
    }

    return false;
}

bool Holds(Span<const PrefabOverrideEntryRef> entries, Kind kind, uint32 entry) noexcept {
    for (const PrefabOverrideEntryRef& held : entries) {
        if (held.kind == kind && held.entry == entry) {
            return true;
        }
    }

    return false;
}

// set의 type 행 버전을 하나 올린다(검토 — 마이그레이션 전 옛 버전 기록처럼).
void Stale(PrefabOverrideSet& set, Guid type) noexcept {
    bool found = false;
    for (PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            ++row.version;
            found = true;
        }
    }

    CHECK(found);
}

const PrefabTypeVersion* RowOf(const PrefabOverrideSet& set, Guid type) noexcept {
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            return &row;
        }
    }

    return nullptr;
}

// 값 항목을 형식 불일치로 바꾼다(int 필드에 Guid wire — spawn이 TypeMismatch로 넘긴다).
void Mismatch(PrefabValueOverride& value) noexcept {
    value.wireType = GuidWire;
    value.payload.Clear();
    for (usize index = 0; index < GuidWireBytes; ++index) {
        REQUIRE(value.payload.TryPushBack(static_cast<uint8>(index + 1)));
    }
}

// id 추적 항목이다(없으면 CHECK 실패 + 빈 항목 — 뒤 단언이 함께 실패한다).
const PrefabInstanceRecord& RecordOf(CollectScene& scene, PrefabInstanceId id) noexcept {
    static SystemAllocator fallback;
    static PrefabInstanceRecord missing(fallback);
    const PrefabInstanceRecord* record = scene.prefabs->FindInstance(id);
    CHECK(record != nullptr);
    return record != nullptr ? *record : missing;
}

// 원형 Actor a·x와 a·x를 고친 인스턴스에서 모은 집합 S0이다(x 없는 원형 without도 만든다).
struct OrphanScene {
    explicit OrphanScene(CollectScene& owner) noexcept : scene(owner), initial(owner.allocator) {
        a = scene.Author<PrefabOverrideActor>();
        x = scene.Author<PrefabOverrideActor>();
        const ObjectHandle both[] = {a, x};
        const ObjectHandle only[] = {a};
        full = scene.Make(both);
        without = scene.Make(only);
        REQUIRE(full);
        REQUIRE(without);
        aNode = scene.NodeOf(a);
        xNode = scene.NodeOf(x);
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = scene.Spawn(full, nodes);
        REQUIRE(spawned);
        REQUIRE(
            SetValue(*scene.target, nodes[CollectScene::AddressOf(*full, aNode) - 1], OtherValue));
        REQUIRE(SetValue(*scene.target, nodes[CollectScene::AddressOf(*full, xNode) - 1],
                         CarriedValue));
        REQUIRE(scene.Collect(*full, spawned.Value(), nodes.View(), initial));
        REQUIRE(initial.values.Size() == 2);
    }

    CollectScene& scene;
    ObjectHandle a;
    ObjectHandle x;
    Guid aNode;
    Guid xNode;
    SharedPtr<const PrefabArchetype> full;
    SharedPtr<const PrefabArchetype> without;
    PrefabOverrideSet initial;
};

const Guid* ValuePath() noexcept {
    static const Guid path[] = {FieldOf<PrefabOverrideActor>("value")};
    return path;
}

Span<const Guid> ValueSpan() noexcept {
    return Span<const Guid>(ValuePath(), 1);
}

} // namespace

// 노드 X에 값 override를 둔 배치 → prefab에서 X를 지움 → 다시 열기(고아 진단) → 저장
// (CapturePrefabPlacement)한 집합에 X 항목이 옛 주소로 남음(원형 부분 끝, 새 진단 없음) → X를
// 돌려놓고 다시 열면 값이 다시 적용된다.
TEST(PrefabRebase_OrphanOverrideKeptAndReported) {
    CollectScene scene(701);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    Array<ObjectHandle> nodes(scene.allocator);
    auto opened = Track(scene, orphan.without, nodes, &orphan.initial, FirstInstance);
    REQUIRE(opened);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned,
                   Kind::Value, orphan.xNode));
    const uint32 xEntry = ValueIndex(orphan.initial, orphan.xNode, ValueSpan());
    const PrefabInstanceRecord& record = RecordOf(scene, opened.Value().instance);
    REQUIRE(record.unapplied.Size() == 1);
    CHECK(Holds(record.unapplied.View(), Kind::Value, xEntry));

    PrefabPlacement placement(scene.allocator);
    scene.issues.Clear();
    REQUIRE(CapturePrefabPlacement(*scene.prefabs, opened.Value().instance, {}, placement,
                                   &scene.issues));
    CHECK(scene.issues.IsEmpty());
    const PrefabOverrideSet& saved = placement.overrides;
    const uint32 archetypeCount = static_cast<uint32>(orphan.without->NodeInfo().Size());
    REQUIRE(saved.archetypeNodes == archetypeCount + 1);
    CHECK(saved.addresses[archetypeCount].node == orphan.xNode);
    CHECK(saved.addresses[archetypeCount].instancePath.IsEmpty());
    const PrefabValueOverride* carried = FindValue(saved, orphan.xNode, ValueSpan());
    const PrefabValueOverride* source = FindValue(orphan.initial, orphan.xNode, ValueSpan());
    REQUIRE(carried != nullptr);
    REQUIRE(source != nullptr);
    CHECK(carried->wireType == source->wireType);
    CHECK(SameByteArrays(carried->payload, source->payload));
    CHECK(FindValue(saved, orphan.aNode, ValueSpan()) != nullptr);

    // X를 돌려놓은 원형으로 다시 연다 — 진단 없이 옮긴 값이 적용된다.
    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    REQUIRE(Track(scene, orphan.full, returned, &saved, SecondInstance));
    CHECK(scene.spawnIssues.IsEmpty());
    CHECK(
        ValueOf(*scene.target, returned[CollectScene::AddressOf(*orphan.full, orphan.xNode) - 1]) ==
        CarriedValue);
    CHECK(ValueOf(*scene.target,
                  returned[CollectScene::AddressOf(*orphan.full, orphan.aNode) - 1]) == OtherValue);
}

// carriedOut의 key와 섞인 값: 평소 노드 a와 옮긴 노드 x가 둘 다 값 둘·map key 하나를 가지면
// carriedOut은 x의 값 둘과 key 하나의 정렬 뒤 위치만 담는다(a 항목과 섞여도 위치가 맞다).
TEST(PrefabCollect_CarriedOutKeysAndValues) {
    CollectScene scene(725);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle x = AuthorAt(scene, HighNode);
    const ObjectHandle both[] = {a, x};
    const ObjectHandle only[] = {a};
    auto full = scene.Make(both);
    auto without = scene.Make(only);
    REQUIRE(full);
    REQUIRE(without);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    static constexpr uint32 ScoreKey = 5;
    auto edit = [&](Guid node, int32 value) noexcept {
        return scene.target->With<PrefabOverrideActor>(
            nodes[CollectScene::AddressOf(*full, node) - 1],
            [value](PrefabOverrideActor& actor) noexcept {
                actor.value = value;
                actor.limit = value;
                return static_cast<bool>(actor.scores.InsertOrAssign(ScoreKey, value));
            });
    };
    auto editedA = edit(LowNode, OtherValue);
    auto editedX = edit(HighNode, CarriedValue);
    REQUIRE(editedA && editedA.Value());
    REQUIRE(editedX && editedX.Value());
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(CollectWith(scene, *full, spawned.Value(), nodes.View(), initial, {}, {}));
    REQUIRE(initial.values.Size() == 4);
    REQUIRE(initial.keys.Size() == 2);

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    REQUIRE(RecordOf(scene, instance.Value().instance).unapplied.Size() == 3);

    PrefabOverrideSet saved(scene.allocator);
    Array<PrefabOverrideEntryRef> carriedOut(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved, {}, {}, &carriedOut));
    REQUIRE(saved.values.Size() == 4);
    REQUIRE(saved.keys.Size() == 2);
    REQUIRE(carriedOut.Size() == 3);
    const uint32 xAddress = AddressIn(saved, HighNode);
    REQUIRE(xAddress != 0);
    usize carriedValues = 0;
    usize carriedKeys = 0;
    for (const PrefabOverrideEntryRef& ref : carriedOut) {
        if (ref.kind == Kind::Value) {
            REQUIRE(ref.entry < saved.values.Size());
            CHECK(saved.values[ref.entry].address == xAddress);
            ++carriedValues;
        } else if (ref.kind == Kind::Key) {
            REQUIRE(ref.entry < saved.keys.Size());
            CHECK(saved.keys[ref.entry].address == xAddress);
            ++carriedKeys;
        }
    }

    CHECK(carriedValues == 2);
    CHECK(carriedKeys == 1);
    CHECK(carriedOut[0] < carriedOut[1]);
    CHECK(carriedOut[1] < carriedOut[2]);
}

// carriedOut(Docs/Design/Prefab 16.29.5절): 옮긴 값(x)·옮긴 추가 노드(x 아래 C)의 결과 위치만
// 담고 평소 수집 값(a)은 담지 않는다. 위치는 정렬 뒤 out 위치다. 옮길 항목이 없으면 빈다.
TEST(PrefabCollect_CarriedOutPositions) {
    CollectScene scene(724);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle x = AuthorAt(scene, HighNode);
    const ObjectHandle both[] = {a, x};
    const ObjectHandle only[] = {a};
    auto full = scene.Make(both);
    auto without = scene.Make(only);
    REQUIRE(full);
    REQUIRE(without);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    const ObjectHandle xInstance = nodes[CollectScene::AddressOf(*full, HighNode) - 1];
    REQUIRE(
        SetValue(*scene.target, nodes[CollectScene::AddressOf(*full, LowNode) - 1], OtherValue));
    REQUIRE(SetValue(*scene.target, xInstance, CarriedValue));
    auto component = scene.target->AddComponent<PrefabEventComponent>(xInstance);
    REQUIRE(component);
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(CollectWith(scene, *full, spawned.Value(), nodes.View(), initial, {}, guids.Guids()));
    REQUIRE(initial.values.Size() == 2);
    REQUIRE(initial.added.Size() == 1);

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    REQUIRE(RecordOf(scene, instance.Value().instance).unapplied.Size() == 2);

    PrefabOverrideSet saved(scene.allocator);
    Array<PrefabOverrideEntryRef> carriedOut(scene.allocator);
    REQUIRE(carriedOut.TryPushBack(PrefabOverrideEntryRef{Kind::Key, 9}));
    REQUIRE(Carry(scene, instance.Value().instance, saved, {}, {}, &carriedOut));
    REQUIRE(carriedOut.Size() == 2);
    const uint32 xValue = ValueIndex(saved, HighNode, ValueSpan());
    const uint32 aValue = ValueIndex(saved, LowNode, ValueSpan());
    CHECK(Holds(carriedOut.View(), Kind::Value, xValue));
    CHECK(!Holds(carriedOut.View(), Kind::Value, aValue));
    const usize added = AddedIndex(saved, ComponentNode);
    REQUIRE(added < saved.added.Size());
    CHECK(Holds(carriedOut.View(), Kind::Added, static_cast<uint32>(added)));
    CHECK(carriedOut[0] < carriedOut[1]);

    // 옮길 항목이 없는 평소 수집은 빈 표다(들어올 때 비운다).
    PrefabOverrideSet plain(scene.allocator);
    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    input.guids = guids.Guids();
    input.carriedOut = &carriedOut;
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *full, input, plain, &scene.issues));
    CHECK(carriedOut.IsEmpty());
}

// 원형 Actor A에 더한 Component C → A를 지운 prefab → 저장한 집합에 C 추가 항목(Record 그대로)이
// 남고 PrefabAddedNodeParentMissing, A가 돌아오면 C가 다시 생긴다.
TEST(PrefabRebase_OrphanAddedComponentKept) {
    CollectScene scene(702);
    REQUIRE(scene.ready);
    const ObjectHandle a = scene.Author<PrefabOverrideActor>();
    const ObjectHandle b = scene.Author<PrefabOverrideActor>();
    const ObjectHandle both[] = {a, b};
    const ObjectHandle only[] = {b};
    auto full = scene.Make(both);
    auto without = scene.Make(only);
    REQUIRE(full);
    REQUIRE(without);
    const Guid aNode = scene.NodeOf(a);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    auto component = scene.target->AddComponent<PrefabEventComponent>(
        nodes[CollectScene::AddressOf(*full, aNode) - 1]);
    REQUIRE(component);
    REQUIRE(scene.target->With<PrefabEventComponent>(
        component.Value(),
        [](PrefabEventComponent& value) noexcept { value.total = CarriedTotal; }));
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(CollectWith(scene, *full, spawned.Value(), nodes.View(), initial, {}, guids.Guids()));
    REQUIRE(initial.added.Size() == 1);

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabAddedNodeParentMissing,
                   Kind::Added, ComponentNode));
    CHECK(Holds(RecordOf(scene, instance.Value().instance).unapplied.View(), Kind::Added, 0));

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(scene.issues.IsEmpty());
    const uint32 archetypeCount = static_cast<uint32>(without->NodeInfo().Size());
    REQUIRE(saved.archetypeNodes == archetypeCount + 1);
    const uint32 aAddress = AddressIn(saved, aNode);
    CHECK(aAddress == archetypeCount + 1);
    REQUIRE(saved.added.Size() == 1);
    CHECK(saved.added[0].parent == aAddress);
    CHECK(saved.addresses[saved.archetypeNodes].node == ComponentNode);
    CHECK(SameByteArrays(saved.added[0].record, initial.added[0].record));

    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    REQUIRE(Track(scene, full, returned, &saved, SecondInstance, &added));
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle restored = AddedHandle(added.View(), ComponentNode);
    REQUIRE(!restored.IsNull());
    CHECK(TotalOf(*scene.target, restored) == CarriedTotal);
}

// 타입 버전이 다른 노드의 값 항목(검토)이 다시 저장해도 옛 타입 행과 함께 남는다.
TEST(PrefabRebase_ReviewEntryKept) {
    CollectScene scene(703);
    REQUIRE(scene.ready);
    const ObjectHandle a = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {a};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid aNode = scene.NodeOf(a);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(SetValue(*scene.target, nodes[0], CarriedValue));
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), initial));
    const Guid type = GeneratedType<PrefabOverrideActor>::Id();
    Stale(initial, type);
    const uint32 staleVersion = RowOf(initial, type)->version;

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, archetype, opened, &initial, FirstInstance);
    REQUIRE(instance);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview,
                   Kind::Value, aNode));
    CHECK(ValueOf(*scene.target, opened[0]) != CarriedValue);

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(scene.issues.IsEmpty());
    const PrefabValueOverride* kept = FindValue(saved, aNode, ValueSpan());
    REQUIRE(kept != nullptr);
    CHECK(SameByteArrays(kept->payload, initial.values[0].payload));
    REQUIRE(RowOf(saved, type) != nullptr);
    CHECK(RowOf(saved, type)->version == staleVersion);
}

// 사라진 노드 X 때문에 번호 표가 항등이 아닐 때: 정수만 담은 검토 값 항목은 남고, 다시 매길 참조를
// 담은 검토 항목(값 단위 partner·옛 버전 Record의 추가 Actor)은 검토 진단과 함께 버려진다.
TEST(PrefabRebase_ReviewEntryRenumbered) {
    CollectScene scene(704);
    REQUIRE(scene.ready);
    const ObjectHandle x = AuthorAt(scene, LowNode);
    const ObjectHandle a = AuthorAt(scene, MiddleNode);
    const ObjectHandle b = AuthorAt(scene, HighNode);
    const ObjectHandle all[] = {x, a, b};
    const ObjectHandle kept[] = {a, b};
    auto full = scene.Make(all);
    auto without = scene.Make(kept);
    REQUIRE(full);
    REQUIRE(without);
    const Guid aNode = scene.NodeOf(a);
    const Guid bNode = scene.NodeOf(b);
    // X가 B 앞이라 X가 빠지면 B 번호가 바뀐다(B를 가리키는 참조를 다시 써야 한다).
    REQUIRE(CollectScene::AddressOf(*full, bNode) != CollectScene::AddressOf(*without, bNode));
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    const ObjectHandle aInstance = nodes[CollectScene::AddressOf(*full, aNode) - 1];
    const ObjectHandle bInstance = nodes[CollectScene::AddressOf(*full, bNode) - 1];
    REQUIRE(SetValue(*scene.target, aInstance, CarriedValue));
    REQUIRE(SetPartner(*scene.target, aInstance, bInstance));
    const ObjectHandle mover = scene.Outside<PrefabOverrideActor>();
    REQUIRE(SetPartner(*scene.target, mover, bInstance));
    AddedGuids guids;
    guids.Add(mover, MovedNode);
    const ObjectHandle roots[] = {mover};
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(
        CollectWith(scene, *full, spawned.Value(), nodes.View(), initial, roots, guids.Guids()));
    REQUIRE(initial.added.Size() == 1);
    const Guid type = GeneratedType<PrefabOverrideActor>::Id();
    Stale(initial, type);
    // 추가 Actor는 노드 버전과 Record 머리 버전이 모두 옛 버전이다.
    const uint32 current = GeneratedType<PrefabOverrideActor>::Schema().version;
    Array<uint8>& record = initial.added[0].record;
    REQUIRE(record.Size() > HeaderVersionOffset + 4);
    uint32 header = 0;
    for (usize index = 0; index < 4; ++index) {
        header |= static_cast<uint32>(record[HeaderVersionOffset + index]) << (8 * index);
    }

    REQUIRE(header == current);
    for (usize index = 0; index < 4; ++index) {
        record[HeaderVersionOffset + index] = static_cast<uint8>((current + 1) >> (8 * index));
    }

    initial.added[0].schemaVersion = current + 1;
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    const Span<const PrefabOverrideEntryRef> table =
        RecordOf(scene, instance.Value().instance).unapplied.View();
    CHECK(Holds(table, Kind::Value, ValueIndex(initial, aNode, ValueSpan())));
    CHECK(Holds(table, Kind::Value, ValueIndex(initial, aNode, partnerPath)));
    CHECK(Holds(table, Kind::Added, 0));

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(FindValue(saved, aNode, ValueSpan()) != nullptr);
    CHECK(FindValue(saved, aNode, partnerPath) == nullptr);
    CHECK(AddedIndex(saved, MovedNode) == saved.added.Size());
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value,
                   aNode));
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Added,
                   MovedNode));
    CHECK(scene.issues.Size() == 2);
}

// 노드가 돌아온 뒤 사용자가 새 값을 쓰면 새 값 하나다. 노드가 있는 채 옮기던 항목(형식 불일치)도
// 같은 단위를 사용자가 새로 쓰면 옮긴 항목을 버린다(규칙 4 — 진단 없음).
TEST(PrefabRebase_ReturnedNodeOverwritesCarried) {
    CollectScene scene(705);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, orphan.without, opened, &orphan.initial, FirstInstance);
    REQUIRE(instance);
    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved));

    Array<ObjectHandle> returned(scene.allocator);
    auto back = Track(scene, orphan.full, returned, &saved, SecondInstance);
    REQUIRE(back);
    CHECK(RecordOf(scene, back.Value().instance).unapplied.IsEmpty());
    const ObjectHandle xInstance =
        returned[CollectScene::AddressOf(*orphan.full, orphan.xNode) - 1];
    CHECK(ValueOf(*scene.target, xInstance) == CarriedValue);
    REQUIRE(SetValue(*scene.target, xInstance, NewValue));
    PrefabOverrideSet rewritten(scene.allocator);
    REQUIRE(Carry(scene, back.Value().instance, rewritten));
    usize xValues = 0;
    const uint32 xAddress = AddressIn(rewritten, orphan.xNode);
    for (const PrefabValueOverride& value : rewritten.values) {
        xValues += value.address == xAddress ? 1 : 0;
    }

    CHECK(xValues == 1);
    CHECK(rewritten.archetypeNodes == orphan.full->NodeInfo().Size());

    // 노드가 있는 채 옮기던 같은 단위: 형식 불일치로 넘긴 a.value를 사용자가 새로 쓴다.
    PrefabOverrideSet mismatched(scene.allocator);
    REQUIRE(CopyPrefabOverrideSet(orphan.initial, mismatched));
    const uint32 aEntry = ValueIndex(mismatched, orphan.aNode, ValueSpan());
    const uint32 normalWire = mismatched.values[aEntry].wireType;
    Mismatch(mismatched.values[aEntry]);
    scene.spawnIssues.Clear();
    Array<ObjectHandle> third(scene.allocator);
    auto typed = Track(scene, orphan.full, third, &mismatched, ThirdInstance);
    REQUIRE(typed);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabOverrideTypeMismatch,
                   Kind::Value, orphan.aNode));
    CHECK(Holds(RecordOf(scene, typed.Value().instance).unapplied.View(), Kind::Value, aEntry));
    REQUIRE(SetValue(*scene.target, third[CollectScene::AddressOf(*orphan.full, orphan.aNode) - 1],
                     NewValue));
    PrefabOverrideSet fresh(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, typed.Value().instance, fresh));
    CHECK(scene.issues.IsEmpty());
    const PrefabValueOverride* written = FindValue(fresh, orphan.aNode, ValueSpan());
    REQUIRE(written != nullptr);
    CHECK(written->wireType == normalWire);
}

// RevertPrefabCarriedEntry 뒤 저장하면 항목이 없다. 표에 없는 항목 NotFound, 값·key·추가가 아닌
// 종류 InvalidArgument, 낡은 id StaleHandle.
TEST(PrefabRebase_CarriedEntryRevert) {
    CollectScene scene(706);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, orphan.without, opened, &orphan.initial, FirstInstance);
    REQUIRE(instance);
    const PrefabInstanceId id = instance.Value().instance;
    const PrefabOverrideEntryRef entry{Kind::Value,
                                       ValueIndex(orphan.initial, orphan.xNode, ValueSpan())};
    CHECK(RevertPrefabCarriedEntry(*scene.prefabs, id, PrefabOverrideEntryRef{Kind::Removed, 0})
              .Error() == ErrorCode::InvalidArgument);
    CHECK(RevertPrefabCarriedEntry(*scene.prefabs, PrefabInstanceId{}, entry).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(RevertPrefabCarriedEntry(*scene.prefabs, id, entry));
    CHECK(RecordOf(scene, id).unapplied.IsEmpty());
    CHECK(RevertPrefabCarriedEntry(*scene.prefabs, id, entry).Error() == ErrorCode::NotFound);
    auto forgotten = scene.prefabs->ForgetUnappliedEntry(id, entry);
    CHECK(forgotten && !forgotten.Value());
    CHECK(scene.prefabs->ForgetUnappliedEntry(PrefabInstanceId{}, entry).Error() ==
          ErrorCode::StaleHandle);

    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, id, saved));
    CHECK(AddressIn(saved, orphan.xNode) == 0);
    CHECK(saved.archetypeNodes == orphan.without->NodeInfo().Size());
    CHECK(FindValue(saved, orphan.aNode, ValueSpan()) != nullptr);
}

// 같은 상태를 두 번 저장하면 같은 집합이다(옮긴 원형 주소·추가 노드 포함).
TEST(PrefabRebase_CarriedDeterministic) {
    CollectScene scene(707);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, orphan.without, opened, &orphan.initial, FirstInstance);
    REQUIRE(instance);
    PrefabOverrideSet first(scene.allocator);
    PrefabOverrideSet second(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, first));
    REQUIRE(Carry(scene, instance.Value().instance, second));
    CHECK(SameSets(first, second));
    // 옮긴 집합으로 다시 열고 바로 저장해도 같다(고아는 다시 고아로 옮겨진다).
    Array<ObjectHandle> again(scene.allocator);
    auto reopened = Track(scene, orphan.without, again, &first, SecondInstance);
    REQUIRE(reopened);
    PrefabOverrideSet third(scene.allocator);
    REQUIRE(Carry(scene, reopened.Value().instance, third));
    CHECK(SameSets(first, third));
}

namespace {

// 원형 {X, A}와, X.partner = 추가 Actor M·X 아래 추가 Component C로 고친 인스턴스에서 모은
// 집합이다.
struct RenumberScene {
    explicit RenumberScene(CollectScene& owner) noexcept : scene(owner), initial(owner.allocator) {
        const ObjectHandle x = AuthorAt(scene, LowNode);
        const ObjectHandle a = AuthorAt(scene, MiddleNode);
        const ObjectHandle both[] = {x, a};
        const ObjectHandle only[] = {a};
        full = scene.Make(both);
        without = scene.Make(only);
        REQUIRE(full);
        REQUIRE(without);
        xNode = scene.NodeOf(x);
        aNode = scene.NodeOf(a);
        // X가 A 앞이다(X가 빠지면 옛 번호 표가 항등이 아니다).
        REQUIRE(CollectScene::AddressOf(*full, xNode) < CollectScene::AddressOf(*full, aNode));
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = scene.Spawn(full, nodes);
        REQUIRE(spawned);
        const ObjectHandle xInstance = nodes[CollectScene::AddressOf(*full, xNode) - 1];
        const ObjectHandle mover = scene.Outside<PrefabOverrideActor>();
        REQUIRE(SetPartner(*scene.target, xInstance, mover));
        REQUIRE(SetValue(*scene.target, nodes[CollectScene::AddressOf(*full, aNode) - 1],
                         InjectedTotal));
        auto component = scene.target->AddComponent<PrefabEventComponent>(xInstance);
        REQUIRE(component);
        REQUIRE(scene.target->With<PrefabEventComponent>(
            component.Value(),
            [](PrefabEventComponent& value) noexcept { value.total = CarriedTotal; }));
        AddedGuids guids;
        guids.Add(component.Value(), ComponentNode);
        guids.Add(mover, MovedNode);
        const ObjectHandle roots[] = {mover};
        REQUIRE(CollectWith(scene, *full, spawned.Value(), nodes.View(), initial, roots,
                            guids.Guids()));
        REQUIRE(initial.added.Size() == 2);
    }

    CollectScene& scene;
    Guid xNode;
    Guid aNode;
    SharedPtr<const PrefabArchetype> full;
    SharedPtr<const PrefabArchetype> without;
    PrefabOverrideSet initial;
};

} // namespace

// 옮긴 원형 주소 X를 넣은 뒤: 평소 추가 노드 M을 가리키는 옮긴 값 X.partner, 옮긴 추가 노드 C의
// parent가 새 번호로 맞는 노드를 가리킨다(다시 spawn해 대상 대조).
TEST(PrefabRebase_CarriedRenumbersPayload) {
    CollectScene scene(708);
    REQUIRE(scene.ready);
    RenumberScene renumber(scene);
    Array<ObjectHandle> opened(scene.allocator);
    Array<PrefabSpawnedNode> openedAdded(scene.allocator);
    auto instance =
        Track(scene, renumber.without, opened, &renumber.initial, FirstInstance, &openedAdded);
    REQUIRE(instance);
    CHECK(!AddedHandle(openedAdded.View(), MovedNode).IsNull());
    CHECK(AddedHandle(openedAdded.View(), ComponentNode).IsNull());

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(scene.issues.IsEmpty());
    const uint32 xAddress = AddressIn(saved, renumber.xNode);
    const uint32 moverAddress = AddressIn(saved, MovedNode);
    const uint32 componentAddress = AddressIn(saved, ComponentNode);
    CHECK(xAddress == renumber.without->NodeInfo().Size() + 1);
    CHECK(moverAddress > saved.archetypeNodes);
    CHECK(componentAddress > moverAddress);
    // 옛 집합 번호와 다르다(번호 표가 항등이 아니다).
    CHECK(xAddress != AddressIn(renumber.initial, renumber.xNode));
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
    const PrefabValueOverride* partner = FindValue(saved, renumber.xNode, partnerPath);
    REQUIRE(partner != nullptr);
    CHECK(ReadU32(partner->payload) == moverAddress);
    const usize component = AddedIndex(saved, ComponentNode);
    REQUIRE(component < saved.added.Size());
    CHECK(saved.added[component].parent == xAddress);

    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    REQUIRE(Track(scene, renumber.full, returned, &saved, SecondInstance, &added));
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle xInstance =
        returned[CollectScene::AddressOf(*renumber.full, renumber.xNode) - 1];
    const ObjectHandle mover = AddedHandle(added.View(), MovedNode);
    REQUIRE(!mover.IsNull());
    CHECK(PartnerOf(*scene.target, xInstance) == mover);
    const ObjectHandle restored = AddedHandle(added.View(), ComponentNode);
    REQUIRE(!restored.IsNull());
    CHECK(TotalOf(*scene.target, restored) == CarriedTotal);
    auto outer = scene.target->Objects().GetOuter(scene.target->Access(), restored);
    CHECK(outer && outer.Value() == xInstance);
}

// 옮긴 추가 노드 C를 주소로 둔 값 항목이 있어도 수집은 편집 범위 검사(원형 노드 값만)를 거치지
// 않아 Fatal 없이 지나가고, C가 돌아오면 그 값이 Record 위에 적용된다.
TEST(PrefabRebase_CarriedAddedValuesNoFatal) {
    CollectScene scene(709);
    REQUIRE(scene.ready);
    RenumberScene renumber(scene);
    // C(추가 노드 — 원형 노드보다 뒤 번호라 값 끝에 두어도 정렬이 맞다)에 total 값 항목을 넣는다
    // (int 값 wire는 a.value 항목에서 빌린다).
    PrefabOverrideSet& initial = renumber.initial;
    const PrefabValueOverride* sample = FindValue(initial, renumber.aNode, ValueSpan());
    REQUIRE(sample != nullptr);
    PrefabValueOverride injected(scene.allocator);
    injected.address = AddressIn(initial, ComponentNode);
    injected.wireType = sample->wireType;
    REQUIRE(injected.address > initial.archetypeNodes);
    REQUIRE(injected.path.TryPushBack(FieldOf<PrefabEventComponent>("total")));
    REQUIRE(injected.payload.TryAppend(sample->payload.View()));
    REQUIRE(initial.values.TryPushBack(Move(injected)));
    const PrefabTypeVersion componentRow{GeneratedType<PrefabEventComponent>::Id(),
                                         GeneratedType<PrefabEventComponent>::Schema().version};
    REQUIRE(initial.typeVersions.TryPushBack(componentRow));
    initial.typeVersions.Sort(
        [](const PrefabTypeVersion& left, const PrefabTypeVersion& right) noexcept {
            return GuidLess(left.type, right.type);
        });
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, initial, PrefabOverrideSource::Caller));

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, renumber.without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    const uint32 injectedEntry = static_cast<uint32>(initial.values.Size() - 1);
    CHECK(Holds(RecordOf(scene, instance.Value().instance).unapplied.View(), Kind::Value,
                injectedEntry));

    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    const Guid totalPath[] = {FieldOf<PrefabEventComponent>("total")};
    const PrefabValueOverride* total = FindValue(saved, ComponentNode, totalPath);
    REQUIRE(total != nullptr);
    CHECK(total->address > saved.archetypeNodes);
    REQUIRE(RowOf(saved, componentRow.type) != nullptr);

    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    REQUIRE(Track(scene, renumber.full, returned, &saved, SecondInstance, &added));
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle restored = AddedHandle(added.View(), ComponentNode);
    REQUIRE(!restored.IsNull());
    CHECK(TotalOf(*scene.target, restored) == InjectedTotal);
}

// 같은 타입의 옛 버전 옮긴 항목과 새 버전 평소 항목 → 옮긴 항목을 버리고 검토 진단(Error 로그).
TEST(PrefabRebase_CarriedVersionConflictDropped) {
    CollectScene scene(710);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    PrefabOverrideSet stale(scene.allocator);
    REQUIRE(CopyPrefabOverrideSet(orphan.initial, stale));
    const Guid type = GeneratedType<PrefabOverrideActor>::Id();
    Stale(stale, type);
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, orphan.full, opened, &stale, FirstInstance);
    REQUIRE(instance);
    CHECK(RecordOf(scene, instance.Value().instance).unapplied.Size() == 2);

    // 옮기기만 하면 둘 다 옛 행과 함께 남는다.
    PrefabOverrideSet untouched(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, untouched));
    CHECK(untouched.values.Size() == 2);
    CHECK(RowOf(untouched, type)->version == RowOf(stale, type)->version);

    // 사용자가 같은 타입 노드 a를 새로 고치면 평소 행이 지금 버전이다 — 옮긴 x 항목을 버린다.
    REQUIRE(SetValue(*scene.target, opened[CollectScene::AddressOf(*orphan.full, orphan.aNode) - 1],
                     NewValue));
    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    REQUIRE(saved.values.Size() == 1);
    CHECK(saved.values[0].address == AddressIn(saved, orphan.aNode));
    CHECK(RowOf(saved, type)->version == GeneratedType<PrefabOverrideActor>::Schema().version);
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value,
                   orphan.xNode));
    CHECK(scene.issues.Size() == 1);
}

// RevertPrefabCarriedEntry(추가 항목) 뒤 record.added·overrides.added 평행과 overrides가
// 그대로이고, 그 노드를 주소로 둔 값 표지도 함께 빠진다. 다음 저장에 C·그 값이 없다.
TEST(PrefabRebase_RevertCarriedKeepsRecord) {
    CollectScene scene(711);
    REQUIRE(scene.ready);
    RenumberScene renumber(scene);
    PrefabOverrideSet& initial = renumber.initial;
    const PrefabValueOverride* sample = FindValue(initial, renumber.aNode, ValueSpan());
    REQUIRE(sample != nullptr);
    PrefabValueOverride injected(scene.allocator);
    injected.address = AddressIn(initial, ComponentNode);
    injected.wireType = sample->wireType;
    REQUIRE(injected.path.TryPushBack(FieldOf<PrefabEventComponent>("total")));
    REQUIRE(injected.payload.TryAppend(sample->payload.View()));
    REQUIRE(initial.values.TryPushBack(Move(injected)));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, initial, PrefabOverrideSource::Caller));

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, renumber.without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    const PrefabInstanceId id = instance.Value().instance;
    const usize component = AddedIndex(initial, ComponentNode);
    const PrefabInstanceRecord& record = RecordOf(scene, id);
    REQUIRE(Holds(record.unapplied.View(), Kind::Added, static_cast<uint32>(component)));
    REQUIRE(record.unapplied.Size() == 3);
    PrefabOverrideSet before(scene.allocator);
    REQUIRE(CopyPrefabOverrideSet(record.overrides, before));
    const usize addedBefore = record.added.Size();

    REQUIRE(RevertPrefabCarriedEntry(
        *scene.prefabs, id, PrefabOverrideEntryRef{Kind::Added, static_cast<uint32>(component)}));
    // X.partner 값 표지만 남는다(C와 C의 total 값 표지는 빠진다).
    REQUIRE(record.unapplied.Size() == 1);
    CHECK(record.unapplied[0].kind == Kind::Value);
    CHECK(SameSets(record.overrides, before));
    CHECK(record.added.Size() == addedBefore);
    CHECK(record.added.Size() == record.overrides.added.Size());

    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, id, saved));
    CHECK(AddressIn(saved, ComponentNode) == 0);
    CHECK(AddressIn(saved, MovedNode) != 0);
    CHECK(AddressIn(saved, renumber.xNode) != 0);
}

// 원형에서 사라진 노드의 삭제 항목은 옮기지 않는다 — 노드가 돌아오면 삭제도 없다(의도).
TEST(PrefabRebase_RemovedEntryForgottenWhenNodeReturns) {
    CollectScene scene(712);
    REQUIRE(scene.ready);
    const ObjectHandle a = scene.Author<PrefabOverrideActor>();
    const ObjectHandle x = scene.Author<PrefabOverrideActor>();
    const ObjectHandle both[] = {a, x};
    const ObjectHandle only[] = {a};
    auto full = scene.Make(both);
    auto without = scene.Make(only);
    REQUIRE(full);
    REQUIRE(without);
    const uint32 xAddress = CollectScene::AddressOf(*full, scene.NodeOf(x));
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    REQUIRE(scene.target->DestroyActor(nodes[xAddress - 1]));
    REQUIRE(scene.target->Tick(FrameSeconds));
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(scene.Collect(*full, spawned.Value(), nodes.View(), initial));
    REQUIRE(initial.removed.Size() == 1);

    scene.spawnIssues.Clear();
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    CHECK(scene.spawnIssues.IsEmpty());
    CHECK(RecordOf(scene, instance.Value().instance).unapplied.IsEmpty());
    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(saved.removed.IsEmpty());

    Array<ObjectHandle> returned(scene.allocator);
    REQUIRE(Track(scene, full, returned, &saved, SecondInstance));
    CHECK(!returned[xAddress - 1].IsNull());
}

// 같은 노드의 두 필드를 옮기다가(형식 불일치) 한 필드만 사용자가 새로 쓰면 그 필드는 새 값, 다른
// 필드는 옮긴 값이다.
TEST(PrefabRebase_CarriedFieldUnitWins) {
    CollectScene scene(713);
    REQUIRE(scene.ready);
    const ObjectHandle a = scene.Author<PrefabOverrideActor>();
    const ObjectHandle roots[] = {a};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const Guid aNode = scene.NodeOf(a);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    REQUIRE(SetValue(*scene.target, nodes[0], CarriedValue));
    REQUIRE(scene.target->With<PrefabOverrideActor>(
        nodes[0], [](PrefabOverrideActor& value) noexcept { value.point.x = PointValue; }));
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), initial));
    const Guid pointPath[] = {FieldOf<PrefabOverrideActor>("point"),
                              FieldOf<world_fixture::PrefabOverridePoint>("x")};
    const uint32 valueEntry = ValueIndex(initial, aNode, ValueSpan());
    const uint32 pointEntry = ValueIndex(initial, aNode, pointPath);
    const uint32 normalWire = initial.values[valueEntry].wireType;
    Mismatch(initial.values[valueEntry]);
    Mismatch(initial.values[pointEntry]);

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, archetype, opened, &initial, FirstInstance);
    REQUIRE(instance);
    REQUIRE(RecordOf(scene, instance.Value().instance).unapplied.Size() == 2);
    REQUIRE(SetValue(*scene.target, opened[0], NewValue));
    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    REQUIRE(saved.values.Size() == 2);
    const PrefabValueOverride* written = FindValue(saved, aNode, ValueSpan());
    const PrefabValueOverride* carried = FindValue(saved, aNode, pointPath);
    REQUIRE(written != nullptr);
    REQUIRE(carried != nullptr);
    CHECK(written->wireType == normalWire);
    CHECK(carried->wireType == GuidWire);
    CHECK(carried->payload.Size() == GuidWireBytes);
}

// 옮기기 입력 계약: set 없이 항목, 범위 밖 번호, 삭제 종류는 InvalidArgument이고 out이 빈다.
TEST(PrefabRebase_CarriedInputContract) {
    CollectScene scene(714);
    REQUIRE(scene.ready);
    OrphanScene orphan(scene);
    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, orphan.without, opened, &orphan.initial, FirstInstance);
    REQUIRE(instance);
    const PrefabInstanceRecord& record = RecordOf(scene, instance.Value().instance);
    PrefabCollectInput input;
    input.instanceGuid = record.instanceGuid;
    input.nodes = record.nodes.View();
    input.spawned = &record.overrides;
    PrefabOverrideSet out(scene.allocator);
    const PrefabOverrideEntryRef outside[] = {{Kind::Value, 99}};
    const PrefabOverrideEntryRef removed[] = {{Kind::Removed, 0}};
    input.carried.entries = record.unapplied.View();
    CHECK(CollectPrefabOverrides(*scene.prefabs, *record.archetype, input, out).Error() ==
          ErrorCode::InvalidArgument);
    input.carried.set = &record.overrides;
    input.carried.entries = outside;
    CHECK(CollectPrefabOverrides(*scene.prefabs, *record.archetype, input, out).Error() ==
          ErrorCode::InvalidArgument);
    input.carried.entries = removed;
    CHECK(CollectPrefabOverrides(*scene.prefabs, *record.archetype, input, out).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(out.addresses.IsEmpty());
    // 빈 항목이면 옮기지 않는다(set이 null이어도).
    input.carried = PrefabCollectCarried{};
    REQUIRE(CollectPrefabOverrides(*scene.prefabs, *record.archetype, input, out));
    CHECK(AddressIn(out, orphan.xNode) == 0);
}

namespace {

// 스키마에 없는 필드 ID(사라진 필드)와 등록되지 않은 타입이다.
constexpr Guid GoneField{0x43415246, 1};
constexpr Guid GoneNumberField{0x43415246, 2};
constexpr Guid UnknownType{0x43415254, 1};
// Record 머리의 schema 위치다(magic 8 byte·형식 버전 u32 뒤 — little-endian high·low).
constexpr usize HeaderSchemaOffset = 12;
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);

// 값 항목을 수집 순서(주소, 경로 사전순)로 정렬한다.
void SortValues(PrefabOverrideSet& set) noexcept {
    set.values.Sort([](const PrefabValueOverride& left, const PrefabValueOverride& right) noexcept {
        if (left.address != right.address) {
            return left.address < right.address;
        }

        const usize common =
            left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
        for (usize index = 0; index < common; ++index) {
            if (!(left.path[index] == right.path[index])) {
                return GuidLess(left.path[index], right.path[index]);
            }
        }

        return left.path.Size() < right.path.Size();
    });
}

// set에 node 주소의 한 단계 path 값 항목(wire·payload)을 넣는다.
void Inject(PrefabOverrideSet& set, Guid node, Guid field, uint32 wire,
            Span<const uint8> payload) noexcept {
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = AddressIn(set, node);
    value.wireType = wire;
    REQUIRE(value.address != 0);
    REQUIRE(value.path.TryPushBack(field));
    REQUIRE(value.payload.TryAppend(payload));
    REQUIRE(set.values.TryPushBack(Move(value)));
}

// Record 머리 schema를 바꾼다.
void PutHeaderSchema(Array<uint8>& record, Guid schema) noexcept {
    REQUIRE(record.Size() > HeaderSchemaOffset + sizeof(Guid));
    for (usize index = 0; index < sizeof(uint64); ++index) {
        record[HeaderSchemaOffset + index] = static_cast<uint8>(schema.high >> (8 * index));
        record[HeaderSchemaOffset + sizeof(uint64) + index] =
            static_cast<uint8>(schema.low >> (8 * index));
    }
}

// 추가 Actor Record를 한 버전 앞선 Record로 만든다(머리 버전과 노드 schemaVersion — 검토).
void Age(PrefabAddedNode& node) noexcept {
    const uint32 current = GeneratedType<PrefabOverrideActor>::Schema().version;
    REQUIRE(node.record.Size() > HeaderVersionOffset + sizeof(uint32));
    for (usize index = 0; index < sizeof(uint32); ++index) {
        node.record[HeaderVersionOffset + index] = static_cast<uint8>((current + 1) >> (8 * index));
    }

    node.schemaVersion = current + 1;
}

} // namespace

// 번호 표가 항등이 아닐 때(사라진 X가 원형 부분 끝으로 옮겨지고 A 번호가 밀림) 스키마로 풀 수 없는
// 항목도 wire에 바뀔 번호가 없으면 byte 그대로 남는다: X의 사라진 필드 값(I64), A의 형식 불일치
// 값(Guid), 등록되지 않은 타입의 옮긴 추가 노드 C. 사라진 필드라도 U32 값이 옛 번호(A)를 담으면
// 참조일 수 있어 검토 진단과 함께 버린다(16.17절).
TEST(PrefabRebase_UnresolvableCarriedKeptByWire) {
    CollectScene scene(715);
    REQUIRE(scene.ready);
    RenumberScene renumber(scene);
    PrefabOverrideSet& initial = renumber.initial;
    const PrefabValueOverride* sample = FindValue(initial, renumber.aNode, ValueSpan());
    REQUIRE(sample != nullptr);
    const uint32 intWire = sample->wireType;
    Array<uint8> intPayload(scene.allocator);
    REQUIRE(intPayload.TryAppend(sample->payload.View()));
    const uint32 oldA = AddressIn(initial, renumber.aNode);
    const uint8 numberPayload[] = {static_cast<uint8>(oldA), 0, 0, 0};
    Inject(initial, renumber.xNode, GoneField, intWire, intPayload.View());
    Inject(initial, renumber.xNode, GoneNumberField, U32Wire, Span<const uint8>(numberPayload));
    SortValues(initial);
    Mismatch(initial.values[ValueIndex(initial, renumber.aNode, ValueSpan())]);
    const usize component = AddedIndex(initial, ComponentNode);
    REQUIRE(component < initial.added.Size());
    initial.added[component].type = UnknownType;
    PutHeaderSchema(initial.added[component].record, UnknownType);
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, initial, PrefabOverrideSource::Caller));

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, renumber.without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    const Span<const PrefabOverrideEntryRef> table =
        RecordOf(scene, instance.Value().instance).unapplied.View();
    const Guid gone[] = {GoneField};
    const Guid goneNumber[] = {GoneNumberField};
    CHECK(Holds(table, Kind::Value, ValueIndex(initial, renumber.xNode, gone)));
    CHECK(Holds(table, Kind::Value, ValueIndex(initial, renumber.xNode, goneNumber)));
    CHECK(Holds(table, Kind::Value, ValueIndex(initial, renumber.aNode, ValueSpan())));
    CHECK(Holds(table, Kind::Added, static_cast<uint32>(component)));

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, saved, PrefabOverrideSource::Caller));
    // 번호 표가 항등이 아니다(A가 1번, X는 원형 부분 끝).
    CHECK(AddressIn(saved, renumber.aNode) != oldA);
    const PrefabValueOverride* kept = FindValue(saved, renumber.xNode, gone);
    REQUIRE(kept != nullptr);
    CHECK(kept->wireType == intWire);
    CHECK(SameByteArrays(kept->payload, intPayload));
    const PrefabValueOverride* mismatched = FindValue(saved, renumber.aNode, ValueSpan());
    REQUIRE(mismatched != nullptr);
    CHECK(mismatched->wireType == GuidWire);
    const usize carried = AddedIndex(saved, ComponentNode);
    REQUIRE(carried < saved.added.Size());
    CHECK(saved.added[carried].type == UnknownType);
    CHECK(SameByteArrays(saved.added[carried].record, initial.added[component].record));
    CHECK(saved.added[carried].parent == AddressIn(saved, renumber.xNode));
    // U32 값은 참조일 수 있다 — 버리고 검토 진단 하나다.
    CHECK(FindValue(saved, renumber.xNode, goneNumber) == nullptr);
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Value,
                   renumber.xNode));
    CHECK(scene.issues.Size() == 1);
}

// 옮긴 추가 노드 C 위 값 하나만 되돌리면 다음 저장에 그 값이 없고 C는 남는다(표에 없는 값을 다시
// 옮기지 않는다 — 16.17절).
TEST(PrefabRebase_RevertCarriedValueOnAddedNode) {
    CollectScene scene(716);
    REQUIRE(scene.ready);
    RenumberScene renumber(scene);
    PrefabOverrideSet& initial = renumber.initial;
    const PrefabValueOverride* sample = FindValue(initial, renumber.aNode, ValueSpan());
    REQUIRE(sample != nullptr);
    const uint32 intWire = sample->wireType;
    Array<uint8> payload(scene.allocator);
    REQUIRE(payload.TryAppend(sample->payload.View()));
    const Guid total = FieldOf<PrefabEventComponent>("total");
    Inject(initial, ComponentNode, total, intWire, payload.View());
    SortValues(initial);
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, initial, PrefabOverrideSource::Caller));

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, renumber.without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    const PrefabInstanceId id = instance.Value().instance;
    const Guid totalPath[] = {total};
    const PrefabOverrideEntryRef value{Kind::Value, ValueIndex(initial, ComponentNode, totalPath)};
    REQUIRE(Holds(RecordOf(scene, id).unapplied.View(), Kind::Value, value.entry));
    REQUIRE(RevertPrefabCarriedEntry(*scene.prefabs, id, value));
    CHECK(!Holds(RecordOf(scene, id).unapplied.View(), Kind::Value, value.entry));

    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, id, saved));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, saved, PrefabOverrideSource::Caller));
    CHECK(FindValue(saved, ComponentNode, totalPath) == nullptr);
    CHECK(AddedIndex(saved, ComponentNode) < saved.added.Size());
}

// 다시 쓰기를 되풀이한다: 첫 다시 쓰기가 옛 버전 추가 Actor M(B를 가리킴 — B 번호가 밀림)을 버리면
// 번호를 다시 매겨 뒤 옮긴 추가 노드 C의 번호가 하나 당겨지고, C의 부모·Record가 맞아 X가 돌아오면
// C가 같은 값으로 다시 생긴다(참조를 담은 컴포넌트 fixture가 없어 C Record 참조의 재작성은 코드
// 리뷰로 확인 — 16.17절).
TEST(PrefabRebase_CarriedRewriteRepeats) {
    CollectScene scene(717);
    REQUIRE(scene.ready);
    const ObjectHandle x = AuthorAt(scene, LowNode);
    const ObjectHandle a = AuthorAt(scene, MiddleNode);
    const ObjectHandle b = AuthorAt(scene, HighNode);
    const ObjectHandle all[] = {x, a, b};
    const ObjectHandle kept[] = {a, b};
    auto full = scene.Make(all);
    auto without = scene.Make(kept);
    REQUIRE(full);
    REQUIRE(without);
    const Guid xNode = scene.NodeOf(x);
    const Guid bNode = scene.NodeOf(b);
    const uint32 xFull = CollectScene::AddressOf(*full, xNode);
    REQUIRE(CollectScene::AddressOf(*full, bNode) != CollectScene::AddressOf(*without, bNode));
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    const ObjectHandle mover = scene.Outside<PrefabOverrideActor>();
    REQUIRE(SetPartner(*scene.target, mover, nodes[CollectScene::AddressOf(*full, bNode) - 1]));
    AddedGuids moverGuids;
    moverGuids.Add(mover, MovedNode);
    const ObjectHandle roots[] = {mover};
    PrefabOverrideSet first(scene.allocator);
    REQUIRE(
        CollectWith(scene, *full, spawned.Value(), nodes.View(), first, roots, moverGuids.Guids()));

    // M을 spawn으로 만든 인스턴스에 C를 더해 모은다 — spawn 대응 노드가 새 노드 앞이라 M이 C
    // 앞이다(M을 버리면 C 번호가 당겨진다).
    Array<ObjectHandle> authored(scene.allocator);
    auto edited = Track(scene, full, authored, &first, FirstInstance);
    REQUIRE(edited);
    auto component = scene.target->AddComponent<PrefabEventComponent>(authored[xFull - 1]);
    REQUIRE(component);
    REQUIRE(scene.target->With<PrefabEventComponent>(
        component.Value(),
        [](PrefabEventComponent& value) noexcept { value.total = CarriedTotal; }));
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(Carry(scene, edited.Value().instance, initial, {}, guids.Guids()));
    const usize moverIndex = AddedIndex(initial, MovedNode);
    const usize componentIndex = AddedIndex(initial, ComponentNode);
    REQUIRE(moverIndex < componentIndex);
    REQUIRE(componentIndex < initial.added.Size());
    Age(initial.added[moverIndex]);

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, SecondInstance);
    REQUIRE(instance);
    const Span<const PrefabOverrideEntryRef> table =
        RecordOf(scene, instance.Value().instance).unapplied.View();
    CHECK(Holds(table, Kind::Added, static_cast<uint32>(moverIndex)));
    CHECK(Holds(table, Kind::Added, static_cast<uint32>(componentIndex)));

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, saved, PrefabOverrideSource::Caller));
    CHECK(AddedIndex(saved, MovedNode) == saved.added.Size());
    const usize carried = AddedIndex(saved, ComponentNode);
    REQUIRE(carried < saved.added.Size());
    const uint32 componentAddress = AddressIn(saved, ComponentNode);
    // M이 빠져 옛 번호보다 하나 앞이다.
    CHECK(componentAddress + 1 == AddressIn(initial, ComponentNode));
    CHECK(SameByteArrays(saved.added[carried].record, initial.added[componentIndex].record));
    CHECK(saved.added[carried].parent == AddressIn(saved, xNode));
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabOverrideNeedsReview, Kind::Added,
                   MovedNode));
    CHECK(scene.issues.Size() == 1);

    // X가 돌아오면 C가 다시 생기고 진단이 없다.
    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    REQUIRE(Track(scene, full, returned, &saved, ThirdInstance, &added));
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle restored = AddedHandle(added.View(), ComponentNode);
    REQUIRE(!restored.IsNull());
    CHECK(TotalOf(*scene.target, restored) == CarriedTotal);
}

// 사라진 두 노드 X·Y: 옮긴 X.partner가 가리키는 Y 주소도 원형 부분 끝에 넣어(참조 대상 — 16.17절)
// null로 바꾸지 않고, X·Y가 함께 돌아오면 참조가 이어진다.
TEST(PrefabRebase_CarriedReferenceToMissingNode) {
    CollectScene scene(718);
    REQUIRE(scene.ready);
    const ObjectHandle x = AuthorAt(scene, LowNode);
    const ObjectHandle y = AuthorAt(scene, MiddleNode);
    const ObjectHandle a = AuthorAt(scene, HighNode);
    const ObjectHandle all[] = {x, y, a};
    const ObjectHandle kept[] = {a};
    auto full = scene.Make(all);
    auto without = scene.Make(kept);
    REQUIRE(full);
    REQUIRE(without);
    const Guid xNode = scene.NodeOf(x);
    const Guid yNode = scene.NodeOf(y);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(full, nodes);
    REQUIRE(spawned);
    const ObjectHandle xInstance = nodes[CollectScene::AddressOf(*full, xNode) - 1];
    REQUIRE(SetPartner(*scene.target, xInstance, nodes[CollectScene::AddressOf(*full, yNode) - 1]));
    REQUIRE(SetValue(*scene.target, xInstance, CarriedValue));
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(scene.Collect(*full, spawned.Value(), nodes.View(), initial));

    Array<ObjectHandle> opened(scene.allocator);
    auto instance = Track(scene, without, opened, &initial, FirstInstance);
    REQUIRE(instance);
    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    REQUIRE(ValidatePrefabOverrideSet(scene.allocator, saved, PrefabOverrideSource::Caller));
    CHECK(scene.issues.IsEmpty());
    const uint32 yAddress = AddressIn(saved, yNode);
    REQUIRE(yAddress != 0);
    CHECK(yAddress <= saved.archetypeNodes);
    const Guid partnerPath[] = {FieldOf<PrefabOverrideActor>("partner")};
    const PrefabValueOverride* partner = FindValue(saved, xNode, partnerPath);
    REQUIRE(partner != nullptr);
    CHECK(ReadU32(partner->payload) == yAddress);

    scene.spawnIssues.Clear();
    Array<ObjectHandle> returned(scene.allocator);
    REQUIRE(Track(scene, full, returned, &saved, SecondInstance));
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle xReturned = returned[CollectScene::AddressOf(*full, xNode) - 1];
    CHECK(PartnerOf(*scene.target, xReturned) ==
          returned[CollectScene::AddressOf(*full, yNode) - 1]);
    CHECK(ValueOf(*scene.target, xReturned) == CarriedValue);
}

// ---- 흡수(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.7절·16.29절) ----

namespace {

// actor의 PrefabEventComponent 수다.
usize EventComponentCount(World& world, ObjectHandle actor) noexcept {
    auto components = world.With<Actor>(actor, [&](Actor& value) noexcept {
        usize count = 0;
        for (const ObjectHandle component : value.Components()) {
            count += world.With<PrefabEventComponent>(
                              component, [](PrefabEventComponent&) noexcept { return true; })
                             .IsOk()
                         ? 1
                         : 0;
        }

        return count;
    });
    CHECK(components);
    return components ? components.Value() : 0;
}

// source Actor actor에 total인 PrefabEventComponent를 더한다.
ObjectHandle AuthorComponent(CollectScene& scene, ObjectHandle actor, int32 total) noexcept {
    auto component = scene.source->AddComponent<PrefabEventComponent>(actor);
    CHECK(component);
    if (!component) {
        return ObjectHandle{};
    }

    CHECK(scene.source->With<PrefabEventComponent>(
        component.Value(), [total](PrefabEventComponent& value) noexcept { value.total = total; }));
    return component.Value();
}

} // namespace

// 인스턴스 Actor A에 더한 Component C(NodeGuid ComponentNode)가 원형에 들어가면(Apply 뒤 — 같은
// NodeGuid·같은 Outer·같은 타입) 저장한 집합으로 spawn할 때 새로 만들지 않고 그 원형 노드에 추가
// Record를 적용한다(PrefabAddedNodeAbsorbed). 원형 값(OtherValue — 복사한 인스턴스가 기본으로 둔
// 것처럼 Apply 값과 다르게 둔다)이 아니라 Record 값이고, 다음 수집에서 추가 항목은 사라지고 값
// 차이만 남는다.
TEST(PrefabSpawn_AddedNodeAbsorbed) {
    CollectScene scene(720);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle only[] = {a};
    auto plain = scene.Make(only);
    REQUIRE(plain);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(plain, nodes);
    REQUIRE(spawned);
    const ObjectHandle aInstance = nodes[CollectScene::AddressOf(*plain, LowNode) - 1];
    auto component = scene.target->AddComponent<PrefabEventComponent>(aInstance);
    REQUIRE(component);
    REQUIRE(scene.target->With<PrefabEventComponent>(
        component.Value(),
        [](PrefabEventComponent& value) noexcept { value.total = CarriedTotal; }));
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(CollectWith(scene, *plain, spawned.Value(), nodes.View(), initial, {}, guids.Guids()));
    REQUIRE(initial.added.Size() == 1);

    AddedGuids archetypeGuids;
    archetypeGuids.Add(AuthorComponent(scene, a, OtherValue), ComponentNode);
    auto applied = scene.Make(only, archetypeGuids.Guids());
    REQUIRE(applied);
    const uint32 componentAddress = CollectScene::AddressOf(*applied, ComponentNode);
    REQUIRE(componentAddress != 0);

    Array<ObjectHandle> tracked(scene.allocator);
    Array<PrefabSpawnedNode> added(scene.allocator);
    auto instance = Track(scene, applied, tracked, &initial, FirstInstance, &added);
    REQUIRE(instance);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                   Kind::Added, ComponentNode));
    CHECK(!HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned,
                    Kind::Added, ComponentNode));
    CHECK(AddedHandle(added.View(), ComponentNode).IsNull());
    const ObjectHandle absorbed = tracked[componentAddress - 1];
    REQUIRE(!absorbed.IsNull());
    CHECK(TotalOf(*scene.target, absorbed) == CarriedTotal);
    const ObjectHandle aTracked = tracked[CollectScene::AddressOf(*applied, LowNode) - 1];
    CHECK(EventComponentCount(*scene.target, aTracked) == 1);
    CHECK(RecordOf(scene, instance.Value().instance).unapplied.IsEmpty());

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(saved.added.IsEmpty());
    const Guid totalPath[] = {FieldOf<PrefabEventComponent>("total")};
    CHECK(FindValue(saved, ComponentNode, totalPath) != nullptr);
}

// 같은 추가 Component를 복사해 지닌 두 인스턴스(NodeGuid 유지) 가운데 I1을 Apply한 원형(total =
// CarriedTotal)으로 spawn하면 둘 다 흡수한다. I2가 기본값(0)으로 둔 total은 원형 값이 아니라
// 기본값이다(추가 Record는 전부 Record — 16.29.5절). I1은 원형과 같아 다음 수집에서 아무 항목도
// 남지 않는다.
TEST(PrefabSpawn_CopiedInstanceAbsorbsAfterApply) {
    CollectScene scene(723);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle only[] = {a};
    auto plain = scene.Make(only);
    REQUIRE(plain);
    const int32 totals[] = {CarriedTotal, 0};
    PrefabOverrideSet sets[] = {PrefabOverrideSet(scene.allocator),
                                PrefabOverrideSet(scene.allocator)};
    for (usize copy = 0; copy < 2; ++copy) {
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = scene.Spawn(plain, nodes);
        REQUIRE(spawned);
        auto component = scene.target->AddComponent<PrefabEventComponent>(
            nodes[CollectScene::AddressOf(*plain, LowNode) - 1]);
        REQUIRE(component);
        const int32 total = totals[copy];
        REQUIRE(scene.target->With<PrefabEventComponent>(
            component.Value(),
            [total](PrefabEventComponent& value) noexcept { value.total = total; }));
        AddedGuids guids;
        guids.Add(component.Value(), ComponentNode);
        REQUIRE(CollectWith(scene, *plain, spawned.Value(), nodes.View(), sets[copy], {},
                            guids.Guids()));
        REQUIRE(sets[copy].added.Size() == 1);
    }

    AddedGuids archetypeGuids;
    archetypeGuids.Add(AuthorComponent(scene, a, CarriedTotal), ComponentNode);
    auto applied = scene.Make(only, archetypeGuids.Guids());
    REQUIRE(applied);
    const uint32 componentAddress = CollectScene::AddressOf(*applied, ComponentNode);
    REQUIRE(componentAddress != 0);
    const Guid instances[] = {FirstInstance, SecondInstance};
    for (usize copy = 0; copy < 2; ++copy) {
        scene.spawnIssues.Clear();
        Array<ObjectHandle> tracked(scene.allocator);
        auto instance = Track(scene, applied, tracked, &sets[copy], instances[copy]);
        REQUIRE(instance);
        CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                       Kind::Added, ComponentNode));
        CHECK(TotalOf(*scene.target, tracked[componentAddress - 1]) == totals[copy]);
        PrefabOverrideSet saved(scene.allocator);
        REQUIRE(Carry(scene, instance.Value().instance, saved));
        CHECK(saved.added.IsEmpty());
        const Guid totalPath[] = {FieldOf<PrefabEventComponent>("total")};
        CHECK((FindValue(saved, ComponentNode, totalPath) != nullptr) == (copy == 1));
    }
}

// 인스턴스에 더한 루트 Actor(NodeGuid MovedNode)가 원형 루트로 들어가면 흡수한다: Actor는 원형
// 루트 둘뿐이고(추가 Actor를 따로 만들지 않는다) Entity는 추가 Actor였을 때와 같은
// Derive(I, MovedNode)다(본문 층 — SoftEntityId·세이브 참조가 그대로 맞는다).
TEST(PrefabSpawn_AddedRootActorAbsorbed) {
    CollectScene scene(721);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle only[] = {a};
    auto plain = scene.Make(only);
    REQUIRE(plain);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(plain, nodes);
    REQUIRE(spawned);
    const ObjectHandle mover = scene.Outside<PrefabOverrideActor>();
    REQUIRE(SetValue(*scene.target, mover, CarriedValue));
    AddedGuids guids;
    guids.Add(mover, MovedNode);
    const ObjectHandle roots[] = {mover};
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(
        CollectWith(scene, *plain, spawned.Value(), nodes.View(), initial, roots, guids.Guids()));
    REQUIRE(initial.added.Size() == 1);

    const ObjectHandle moved = AuthorAt(scene, MovedNode);
    REQUIRE(SetValue(*scene.source, moved, OtherValue));
    const ObjectHandle both[] = {a, moved};
    auto applied = scene.Make(both);
    REQUIRE(applied);

    Array<ObjectHandle> tracked(scene.allocator);
    auto instance = Track(scene, applied, tracked, &initial, FirstInstance);
    REQUIRE(instance);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                   Kind::Added, MovedNode));
    CHECK(instance.Value().actors.Size() == 2);
    const ObjectHandle absorbed = tracked[CollectScene::AddressOf(*applied, MovedNode) - 1];
    REQUIRE(!absorbed.IsNull());
    CHECK(ValueOf(*scene.target, absorbed) == CarriedValue);
    auto entity = scene.target->With<Actor>(
        absorbed, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    REQUIRE(entity);
    CHECK(entity.Value() == DerivePrefabEntityId(instance.Value().instanceGuid, MovedNode));

    PrefabOverrideSet saved(scene.allocator);
    scene.issues.Clear();
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(saved.added.IsEmpty());
}

// 같은 NodeGuid의 원형 노드가 다른 Outer 아래면(타입은 같다) 흡수하지 않는다: 추가 항목은 고아로
// unapplied에 남고 만들지 않으며, 원형 노드는 원형 값 그대로다. spawn은 성공한다(주소 겹침 거부를
// 대신한다).
TEST(PrefabSpawn_AddedNodeOuterMismatchOrphaned) {
    CollectScene scene(722);
    REQUIRE(scene.ready);
    const ObjectHandle a = AuthorAt(scene, LowNode);
    const ObjectHandle b = AuthorAt(scene, MiddleNode);
    const ObjectHandle pair[] = {a, b};
    auto plain = scene.Make(pair);
    REQUIRE(plain);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(plain, nodes);
    REQUIRE(spawned);
    const ObjectHandle aInstance = nodes[CollectScene::AddressOf(*plain, LowNode) - 1];
    auto component = scene.target->AddComponent<PrefabEventComponent>(aInstance);
    REQUIRE(component);
    REQUIRE(scene.target->With<PrefabEventComponent>(
        component.Value(),
        [](PrefabEventComponent& value) noexcept { value.total = CarriedTotal; }));
    AddedGuids guids;
    guids.Add(component.Value(), ComponentNode);
    PrefabOverrideSet initial(scene.allocator);
    REQUIRE(CollectWith(scene, *plain, spawned.Value(), nodes.View(), initial, {}, guids.Guids()));
    REQUIRE(initial.added.Size() == 1);

    AddedGuids archetypeGuids;
    archetypeGuids.Add(AuthorComponent(scene, b, OtherValue), ComponentNode);
    auto elsewhere = scene.Make(pair, archetypeGuids.Guids());
    REQUIRE(elsewhere);

    Array<ObjectHandle> tracked(scene.allocator);
    auto instance = Track(scene, elsewhere, tracked, &initial, FirstInstance);
    REQUIRE(instance);
    CHECK(HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabOverrideOrphaned,
                   Kind::Added, ComponentNode));
    CHECK(!HasIssue(scene.spawnIssues.View(), AssetDiagnosticCode::PrefabAddedNodeAbsorbed,
                    Kind::Added, ComponentNode));
    CHECK(Holds(RecordOf(scene, instance.Value().instance).unapplied.View(), Kind::Added, 0));
    const ObjectHandle aTracked = tracked[CollectScene::AddressOf(*elsewhere, LowNode) - 1];
    CHECK(EventComponentCount(*scene.target, aTracked) == 0);
    const ObjectHandle archetypeComponent =
        tracked[CollectScene::AddressOf(*elsewhere, ComponentNode) - 1];
    REQUIRE(!archetypeComponent.IsNull());
    CHECK(TotalOf(*scene.target, archetypeComponent) == OtherValue);

    // 다시 모으면 원형 노드와 같은 주소가 되는 미적용 추가 노드는 진단과 함께 버린다(둘이 한
    // 주소를 써 수집이 실패하지 않는다).
    PrefabOverrideSet saved(scene.allocator);
    REQUIRE(Carry(scene, instance.Value().instance, saved));
    CHECK(saved.added.Size() == 0);
    CHECK(HasIssue(scene.issues.View(), AssetDiagnosticCode::PrefabDuplicateNodeGuid, Kind::Added,
                   ComponentNode));
}

} // namespace rocks::prefab_override_test::carry_file
