#include <PrefabEditor/PrefabOverrideMerge.h>
#include <Serialization/Record.h>
#include <WorldTestFixtures/PrefabMigrateFixture.generated.h>
#include "PrefabOverrideTestScene.h"

// 옛 스키마 버전 variant 집합의 Apply 병합 시험이다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.2절 M1): Merge는 같은 타입의 버전이 다르면 거부하므로 Apply
// 열기는 저장 집합 V를 MigratePrefabOverrideSet로 먼저 올린다. 올린 V는 현재 버전 S_L과 합쳐진다.
namespace rocks::prefab_override_test::migrate_merge_file {

using world_fixture::PrefabMigrateActor;
using world_fixture::PrefabOverridePoint;

namespace {

constexpr uint64 MigrateMergeContext = 9101;
constexpr uint32 OldVersion = 1;
constexpr uint32 StoredCount = 9;
constexpr int64 AppliedX = 30;

// archetype 노드 주소를 둔 집합에 (address, path) 값 항목 하나와 행 하나를 넣는다.
void MigrateMergeFill(PrefabOverrideSet& set, const PrefabArchetype& archetype, uint32 address,
                      Span<const Guid> path, uint32 wire, Span<const uint8> payload,
                      uint32 version) noexcept {
    Allocator& allocator = set.addresses.GetAllocator();
    for (const PrefabNodeInfo& info : archetype.NodeInfo()) {
        PrefabNodeAddress node(allocator);
        node.node = info.node;
        CHECK(set.addresses.TryPushBack(Move(node)));
    }

    set.archetypeNodes = static_cast<uint32>(set.addresses.Size());
    PrefabValueOverride value(allocator);
    value.address = address;
    value.wireType = wire;
    CHECK(value.path.TryAppend(path));
    CHECK(value.payload.TryAppend(payload));
    CHECK(set.values.TryPushBack(Move(value)));
    CHECK(set.typeVersions.TryPushBack(
        PrefabTypeVersion{GeneratedType<PrefabMigrateActor>::Id(), version}));
}

Array<uint8> MigrateMergeLittleEndian(Allocator& allocator, uint64 value, uint32 bytes) noexcept {
    Array<uint8> out(allocator);
    for (uint32 index = 0; index < bytes; ++index) {
        CHECK(out.TryPushBack(static_cast<uint8>(value >> (index * 8))));
    }

    return out;
}

} // namespace

TEST(PrefabMigrateMerge_OldVariantMergesAfterMigrate) {
    CollectScene scene(MigrateMergeContext);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<PrefabMigrateActor>();
    const ObjectHandle roots[] = {actor};
    auto archetype = scene.Make(roots);
    REQUIRE(archetype);
    const uint32 address = CollectScene::AddressOf(*archetype, scene.NodeOf(actor));
    REQUIRE(address != 0);

    const Guid legacy[] = {PrefabMigrateActor::LegacyCountFieldId};
    PrefabOverrideSet stored(scene.allocator);
    MigrateMergeFill(stored, *archetype, address, legacy, static_cast<uint32>(WireType::U32),
                     MigrateMergeLittleEndian(scene.allocator, StoredCount, 4).View(), OldVersion);
    const Guid pointX[] = {FieldOf<PrefabMigrateActor>("point"), FieldOf<PrefabOverridePoint>("x")};
    PrefabOverrideSet apply(scene.allocator);
    MigrateMergeFill(
        apply, *archetype, address, pointX, static_cast<uint32>(WireType::I64),
        MigrateMergeLittleEndian(scene.allocator, static_cast<uint64>(AppliedX), 8).View(),
        GeneratedType<PrefabMigrateActor>::Schema().version);

    // 옛 V는 버전이 달라 Merge가 거부한다.
    PrefabOverrideSet refused(scene.allocator);
    Array<PrefabOverrideIssue> issues(scene.allocator);
    auto merged = MergePrefabOverrideSets(scene.allocator, scene.types, *archetype, stored, apply,
                                          refused, &issues);
    REQUIRE(!merged);
    CHECK(merged.Error() == ErrorCode::InvalidArgument);

    // 올린 V는 S_L과 합쳐진다(count는 지금 필드로, point.x는 S_L 값).
    PrefabOverrideSet migrated(scene.allocator);
    auto done =
        MigratePrefabOverrideSet(scene.allocator, *archetype, scene.types, stored, false, migrated);
    REQUIRE(done);
    REQUIRE(done.Value());
    PrefabOverrideSet result(scene.allocator);
    issues.Clear();
    REQUIRE(MergePrefabOverrideSets(scene.allocator, scene.types, *archetype, migrated, apply,
                                    result, &issues));
    REQUIRE(result.values.Size() == 2);
    REQUIRE(result.typeVersions.Size() == 1);
    CHECK(result.typeVersions[0].version == GeneratedType<PrefabMigrateActor>::Schema().version);
    bool count = false;
    bool point = false;
    for (const PrefabValueOverride& value : result.values) {
        count = count || value.path[0] == FieldOf<PrefabMigrateActor>("count");
        point = point || value.path[0] == FieldOf<PrefabMigrateActor>("point");
    }

    CHECK(count);
    CHECK(point);
}

} // namespace rocks::prefab_override_test::migrate_merge_file
