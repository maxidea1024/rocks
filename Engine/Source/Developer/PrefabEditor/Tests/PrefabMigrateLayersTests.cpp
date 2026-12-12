#include <PrefabEditor/PrefabApplyLayers.h>
#include <WorldTestFixtures/PrefabMigrateFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>
#include "PrefabUnpackOneLevelTestScene.h"

// 저장 중첩 집합이 옛 스키마 버전일 때의 편집기 쌓기 시험이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.2절 M8): Outer의 nested[L].overrides(O)가 버전 1(옛 count
// 필드 ID)이고 인스턴스·Apply 쪽 집합이 버전 2면 Merge는 버전이 달라 거부한다. 한 단계 풀기와 Apply
// 열기의 중첩 층은 O를 그 원형으로 먼저 올려 쌓는다.
namespace rocks::prefab_placement_test::migrate_layers_file {

using namespace one_level_test;
using world_fixture::PrefabMigrateActor;
using world_fixture::PrefabOverridePoint;

namespace {

// 중첩 층 prefab(PrefabMigrateActor 하나)이다.
constexpr uint64 MigrateLeafId = 5795;
constexpr const char* MigrateLeafPath = "/Game/Prefabs/MigrateLeaf";
// Outer 안 중첩 층 배치의 instanceGuid다.
constexpr Guid MigrateLayer{0x4d474c59ull, 1};
// O가 쓴 count(옛 버전으로 바꿔 둔다)와 인스턴스·Apply가 쓰는 point.x다.
constexpr uint32 StoredCount = 5;
constexpr int32 AppliedX = 30;
constexpr uint32 OldVersion = 1;

Array<uint8> MigrateLayersLittleEndian(Allocator& allocator, uint64 value, uint32 bytes) noexcept {
    Array<uint8> out(allocator);
    for (uint32 index = 0; index < bytes; ++index) {
        CHECK(out.TryPushBack(static_cast<uint8>(value >> (index * 8))));
    }

    return out;
}

// node(instancePath는 head가 있으면 [head]) 한 주소의 값 항목 하나와 PrefabMigrateActor 행이다.
bool MigrateLayersSet(PrefabOverrideSet& out, const Guid& head, const Guid& node,
                      Span<const Guid> path, WireType wire, Array<uint8>&& payload,
                      uint32 version) noexcept {
    Allocator& allocator = out.addresses.GetAllocator();
    PrefabNodeAddress address(allocator);
    address.node = node;
    if (!(head == Guid{}) && !address.instancePath.TryPushBack(head)) {
        return false;
    }

    PrefabValueOverride value(allocator);
    value.address = 1;
    value.wireType = static_cast<uint32>(wire);
    if (!out.addresses.TryPushBack(Move(address)) || !value.path.TryAppend(path)) {
        return false;
    }

    value.payload = Move(payload);
    out.archetypeNodes = 1;
    return out.values.TryPushBack(Move(value)).IsOk() &&
           out.typeVersions
               .TryPushBack(PrefabTypeVersion{GeneratedType<PrefabMigrateActor>::Id(), version})
               .IsOk() &&
           ValidatePrefabOverrideSet(allocator, out, PrefabOverrideSource::Caller).IsOk();
}

// MigrateLeaf(PrefabMigrateActor 하나)와 그 중첩 하나(count = StoredCount)·본문 SaveActor 하나인
// Outer를 저장하고, 저장한 O를 옛 버전(count → 옛 필드 ID, 행 버전 1)으로 바꿔 둔다(옛 엔진이 쓴
// 패키지). leaf는 MigrateLeaf 노드의 NodeGuid다.
bool AuthorOldNested(SaveScene& save, Guid& leaf) noexcept {
    if (!save.NewPrefab(MigrateLeafId, MigrateLeafPath)) {
        return false;
    }

    World& world = *save.side.world;
    const ObjectHandle actor = save.Spawn<PrefabMigrateActor>();
    const ObjectHandle leafRoots[] = {actor};
    if (actor.IsNull() || !save.Save(MakePrefabBodySaveInput(leafRoots), MigrateLeafId)) {
        return false;
    }

    leaf = EntityOf(world, actor);
    if (!world.DestroyActor(actor) || !world.Settle()) {
        return false;
    }

    Allocator& allocator = save.scene.env.allocator;
    const Guid count[] = {FieldOf<PrefabMigrateActor>("count")};
    PrefabOverrideSet stored(allocator);
    if (!MigrateLayersSet(stored, Guid{}, leaf, count, WireType::U32,
                          MigrateLayersLittleEndian(allocator, StoredCount, 4),
                          GeneratedType<PrefabMigrateActor>::Schema().version)) {
        return false;
    }

    auto nested = save.Place(MigrateLayer, MigrateLeafId, At(FirstX, 0.0, 0.0), &stored);
    const ObjectHandle body = save.Spawn<SaveActor>();
    if (!nested || body.IsNull()) {
        return false;
    }

    const PrefabInstanceId ids[] = {nested.Value()};
    const ObjectHandle bodyRoots[] = {body};
    if (!save.Save(save.Input(ids, bodyRoots), OuterId) ||
        !OneLevelDestroyInstance(save, nested.Value()) || !world.DestroyActor(body) ||
        !world.Settle()) {
        return false;
    }

    PrefabAsset* outer = save.Asset(OuterId);
    if (outer == nullptr || outer->nested.Size() != 1) {
        return false;
    }

    PrefabOverrideSet& old = outer->nested[0].overrides;
    if (old.values.Size() != 1 || old.typeVersions.Size() != 1 ||
        !(old.values[0].path[0] == count[0])) {
        return false;
    }

    old.values[0].path[0] = PrefabMigrateActor::LegacyCountFieldId;
    old.typeVersions[0].version = OldVersion;
    return true;
}

bool MigrateLayersState(World& world, ObjectHandle actor, uint32& count, int32& x) noexcept {
    return world
        .With<PrefabMigrateActor>(actor,
                                  [&](PrefabMigrateActor& value) noexcept {
                                      count = value.count;
                                      x = value.point.x;
                                  })
        .IsOk();
}

} // namespace

// 한 단계 풀기(M8): 시작 집합 O(버전 1)와 인스턴스 집합의 층 몫(point.x, 버전 2)을 쌓으면 O를 먼저
// 올려 Merge가 통과한다. 남는 인스턴스 J 집합은 버전 2의 count·point.x 둘이고 펼친 값이 그대로다.
TEST(PrefabMigrateLayers_UnpackStacksOldNestedSet) {
    SaveScene save("prefab-migrate-layers-unpack");
    REQUIRE(save.ready);
    Guid leaf;
    REQUIRE(AuthorOldNested(save, leaf));

    Allocator& allocator = save.scene.env.allocator;
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    PrefabOverrideSet instance(allocator);
    REQUIRE(MigrateLayersSet(instance, MigrateLayer, leaf, pointX, WireType::I64,
                             MigrateLayersLittleEndian(allocator, static_cast<uint64>(AppliedX), 8),
                             GeneratedType<PrefabMigrateActor>::Schema().version));
    auto placed = save.Place(FirstInstance, OuterId, At(0.0, 0.0, 0.0), &instance);
    REQUIRE(placed);
    PrefabWorld& prefabs = *save.side.prefabs;
    // 중첩 층 노드는 층 경로로 찾는다.
    const ObjectHandle node = OneLevelNodeOf(prefabs, placed.Value(), MigrateLayer, leaf);
    REQUIRE(!node.IsNull());
    uint32 count = 0;
    int32 x = 0;
    REQUIRE(MigrateLayersState(*save.side.world, node, count, x));
    CHECK(count == StoredCount);
    CHECK(x == AppliedX);

    PrefabUnpackResult result(allocator);
    REQUIRE(UnpackPrefabInstance(*save.side.placements, {}, placed.Value(), result, nullptr,
                                 OneLevelOptions(save)));
    REQUIRE(result.remaining.Size() == 1);
    const PrefabInstanceRecord* remaining = prefabs.FindInstance(result.remaining[0]);
    REQUIRE(remaining != nullptr);
    const PrefabOverrideSet& merged = remaining->overrides;
    CHECK(merged.values.Size() == 2);
    REQUIRE(merged.typeVersions.Size() == 1);
    CHECK(merged.typeVersions[0].version == GeneratedType<PrefabMigrateActor>::Schema().version);
    bool countMigrated = false;
    for (const PrefabValueOverride& value : merged.values) {
        countMigrated = countMigrated || value.path[0] == FieldOf<PrefabMigrateActor>("count");
    }

    CHECK(countMigrated);
    count = 0;
    x = 0;
    REQUIRE(MigrateLayersState(*save.side.world, node, count, x));
    CHECK(count == StoredCount);
    CHECK(x == AppliedX);
}

// Apply 열기 중첩 층(M8): R = Merge(O, S)에서 O(버전 1)를 O로 푼 원형으로 먼저 올리므로 열기가
// 성공하고 세션 중첩 노드에 O의 count와 S의 point.x가 함께 보인다.
TEST(PrefabMigrateLayers_ApplyOpenMergesOldNestedSet) {
    SaveScene save("prefab-migrate-layers-apply");
    REQUIRE(save.ready);
    Guid leaf;
    REQUIRE(AuthorOldNested(save, leaf));

    Allocator& allocator = save.scene.env.allocator;
    PrefabApplyLayers layers(allocator);
    REQUIRE(layers.layers.TryPushBack(PrefabApplyLayer(allocator)));
    PrefabApplyLayer nested(allocator);
    nested.head = MigrateLayer;
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    REQUIRE(MigrateLayersSet(nested.set, Guid{}, leaf, pointX, WireType::I64,
                             MigrateLayersLittleEndian(allocator, static_cast<uint64>(AppliedX), 8),
                             GeneratedType<PrefabMigrateActor>::Schema().version));
    REQUIRE(layers.layers.TryPushBack(Move(nested)));

    OpenWorld open(save);
    REQUIRE(open.ready);
    PrefabEditSession session(allocator);
    PrefabEditOpenInput input;
    input.set = save.scene.set.Get();
    input.placements = open.side.placements.Get();
    input.asset = FixedId(OuterId);
    input.level = open.side.level;
    input.apply = &layers;
    AssetDiagnostic failure;
    REQUIRE(OpenPrefabAssetForEditing(input, session, &failure));
    auto node = FindPrefabNode(*open.side.prefabs, open.NestedOf(session, MigrateLayer), leaf);
    REQUIRE(node);
    uint32 count = 0;
    int32 x = 0;
    REQUIRE(MigrateLayersState(*open.side.world, node.Value(), count, x));
    CHECK(count == StoredCount);
    CHECK(x == AppliedX);
}

} // namespace rocks::prefab_placement_test::migrate_layers_file
