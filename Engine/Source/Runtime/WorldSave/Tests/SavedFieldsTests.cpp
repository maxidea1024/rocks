#include "WorldSaveTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <World/WorldCreationPermit.h>
#include <WorldSave/Private/SavedFields.h>

// 저장 필드 Record의 인코딩·견주기·되돌리기 시험이다(Docs/Design/SaveGame.ko.md 7.1절 SV-D25·D27).
namespace rocks::saved_fields_tests_file {

using namespace world_save;
using namespace world_save_test;
using world_fixture::WorldSaveStaleActor;
using world_fixture::WorldSaveVersionedActor;

namespace {

constexpr Guid UnknownField{0x57535546ull, 1};
constexpr int32 SavedCoins = 12;

Guid FieldIdOf(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

// 정수 필드 하나가 든 Record다.
Result<Array<uint8>> IntRecord(Allocator& allocator, TypeId type, uint32 version, Guid field,
                               int32 value) noexcept {
    ArchiveWriter writer(allocator);
    if (auto written = writer.WriteI64(value); !written) {
        return Result<Array<uint8>>::Failure(written.Error());
    }

    RecordBuilder builder(allocator, type, version);
    if (auto added = builder.AddField(field, WireType::I64, writer.View()); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return builder.Build();
}

struct Applied {
    bool ok = false;
    // 실제로 쓴 필드의 수다.
    usize fields = 0;
    bool applied = false;
    int32 coins = 0;
    int32 plain = 0;
};

// 새 T에 record를 쓴다. 객체는 공개하지 않고 버린다.
template <class T>
Applied Apply(SaveScene& scene, Span<const uint8> record) noexcept {
    Applied out;
    World& world = *scene.world;
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return out;
    }

    ConstructionContext transaction(world.Objects(), world.Access(), permit.Value().CreationKey());
    auto staged = transaction.Create<T>(GeneratedType<T>::Id());
    if (!staged) {
        return out;
    }

    Array<Guid> fields(scene.allocator);
    auto applied = ApplySavedFields(scene.allocator, transaction, staged.Value(), record,
                                    SavedObjectName{FirstEntity, StringView()}, fields);
    out.fields = fields.Size();
    out.ok = applied.IsOk();
    out.applied = applied && applied.Value();
    if (auto value = transaction.Get<T>(staged.Value())) {
        out.coins = value.Value()->coins;
        if constexpr (requires(const T& actor) { actor.plain; }) {
            out.plain = value.Value()->plain;
        }
    }

    return out;
}

} // namespace

// 바뀐 필드만 남고, 되돌린 필드와 기준에 없는 필드는 늘 남는다.
TEST(WorldSave_FieldsKeepOnlyChanges) {
    SaveScene scene(40);
    REQUIRE(scene.ready);
    World& world = *scene.world;
    Allocator& allocator = scene.allocator;
    const ObjectHandle actor = SpawnCrate(world, world.PersistentLevel(), FirstEntity);
    REQUIRE(!actor.IsNull());
    const SavedObjectName name{FirstEntity, StringView()};
    auto before = EncodeSavedFields(allocator, world.Objects(), world.Access(), actor, name);
    REQUIRE(before);
    Array<SavedFieldHash> baseline(allocator);
    REQUIRE(HashSavedFields(allocator, before.Value().View(), baseline));
    // coins, note, stats, target, nearby다.
    CHECK(baseline.Size() == 5);
    auto same = KeepChangedFields(allocator, before.Value().View(), baseline.View());
    REQUIRE(same);
    CHECK(same.Value().IsEmpty());

    REQUIRE(world.With<WorldSaveCrate>(
        actor, [](WorldSaveCrate& crate) noexcept { crate.coins = ChangedCoins; }));
    auto after = EncodeSavedFields(allocator, world.Objects(), world.Access(), actor, name);
    REQUIRE(after);
    const auto kept = [&](Span<const SavedFieldHash> against, Array<SavedFieldHash>& out) noexcept {
        auto record = KeepChangedFields(allocator, after.Value().View(), against);
        return record && !record.Value().IsEmpty() &&
               HashSavedFields(allocator, record.Value().View(), out).IsOk();
    };
    const Guid coins = FieldIdOf(GeneratedType<WorldSaveCrate>::Schema(), "coins");
    const Guid note = FieldIdOf(GeneratedType<WorldSaveCrate>::Schema(), "note");
    Array<SavedFieldHash> changed(allocator);
    REQUIRE(kept(baseline.View(), changed));
    CHECK(changed.Size() == 1 && changed[0].field == coins);

    for (SavedFieldHash& field : baseline) {
        field.restored = field.field == note;
    }

    Array<SavedFieldHash> restored(allocator);
    REQUIRE(kept(baseline.View(), restored));
    CHECK(restored.Size() == 2);
    Array<SavedFieldHash> all(allocator);
    REQUIRE(kept(Span<const SavedFieldHash>(), all));
    CHECK(all.Size() == 5);
}

// 지금 버전의 값은 그대로 쓴다. 모르는 필드와 저장 표시가 없는 필드는 경고하고 건너뛴다.
TEST(WorldSave_FieldsApplySkipsUnknown) {
    SaveScene scene(41);
    REQUIRE(scene.ready);
    Allocator& allocator = scene.allocator;
    const TypeSchema& schema = GeneratedType<WorldSaveVersionedActor>::Schema();
    auto coins =
        IntRecord(allocator, schema.id, schema.version, FieldIdOf(schema, "coins"), SavedCoins);
    REQUIRE(coins);
    const Applied good = Apply<WorldSaveVersionedActor>(scene, coins.Value().View());
    CHECK(good.ok && good.applied && good.coins == SavedCoins && good.plain == 0);
    CHECK(good.fields == 1);

    for (const Guid& field : {FieldIdOf(schema, "plain"), UnknownField}) {
        auto record = IntRecord(allocator, schema.id, schema.version, field, SavedCoins);
        REQUIRE(record);
        LogProbe log("no longer match the class");
        REQUIRE(log.started);
        const Applied skipped = Apply<WorldSaveVersionedActor>(scene, record.Value().View());
        CHECK(skipped.ok && skipped.applied && skipped.coins == 0 && skipped.plain == 0);
        CHECK(skipped.fields == 0 && log.Count() == 1);
    }

    // 형이 바뀐 필드도 건너뛴다. 쓴 것으로 치지 않으므로 다음에 레벨 값과 견준다.
    ArchiveWriter writer(allocator);
    RecordBuilder builder(allocator, schema.id, schema.version);
    REQUIRE(writer.WriteF64(1.5) &&
            builder.AddField(FieldIdOf(schema, "coins"), WireType::F64, writer.View()));
    auto retyped = builder.Build();
    REQUIRE(retyped);
    LogProbe log("no longer match the class");
    REQUIRE(log.started);
    const Applied skipped = Apply<WorldSaveVersionedActor>(scene, retyped.Value().View());
    CHECK(skipped.ok && skipped.applied && skipped.coins == 0 && skipped.fields == 0);
    CHECK(log.Count() == 1);
}

// 옛 버전은 Migrate로 옮긴다. Migrate가 없거나 더 새 버전이면 Error를 내고 레벨 값을 둔다.
TEST(WorldSave_FieldsMigrate) {
    SaveScene scene(42);
    REQUIRE(scene.ready);
    Allocator& allocator = scene.allocator;
    const TypeSchema& schema = GeneratedType<WorldSaveVersionedActor>::Schema();
    auto old =
        IntRecord(allocator, schema.id, 1, WorldSaveVersionedActor::LegacyCoinsFieldId, SavedCoins);
    REQUIRE(old);
    const Applied migrated = Apply<WorldSaveVersionedActor>(scene, old.Value().View());
    CHECK(migrated.ok && migrated.applied && migrated.coins == SavedCoins);
    CHECK(migrated.fields == 1);

    LogProbe log("and no migration", LogLevel::Error);
    REQUIRE(log.started);
    auto newer = IntRecord(allocator, schema.id, 3, FieldIdOf(schema, "coins"), SavedCoins);
    REQUIRE(newer);
    const Applied future = Apply<WorldSaveVersionedActor>(scene, newer.Value().View());
    CHECK(future.ok && !future.applied && future.coins == 0);

    const TypeSchema& stale = GeneratedType<WorldSaveStaleActor>::Schema();
    auto orphan = IntRecord(allocator, stale.id, 1, FieldIdOf(stale, "coins"), SavedCoins);
    REQUIRE(orphan);
    const Applied rejected = Apply<WorldSaveStaleActor>(scene, orphan.Value().View());
    CHECK(rejected.ok && !rejected.applied && rejected.coins == 0);
    CHECK(log.Count() == 2);
}

// 깨진 Record는 Error를 내고 객체를 건드리지 않는다.
TEST(WorldSave_FieldsRejectCorruptRecords) {
    SaveScene scene(43);
    REQUIRE(scene.ready);
    Allocator& allocator = scene.allocator;
    const TypeSchema& schema = GeneratedType<WorldSaveVersionedActor>::Schema();
    auto good =
        IntRecord(allocator, schema.id, schema.version, FieldIdOf(schema, "coins"), SavedCoins);
    REQUIRE(good);
    const Span<const uint8> bytes = good.Value().View();
    LogProbe log("could not be restored", LogLevel::Error);
    REQUIRE(log.started);
    // 어디서 잘려도 거부한다.
    for (usize size = 0; size < bytes.Size(); ++size) {
        const Applied cut =
            Apply<WorldSaveVersionedActor>(scene, Span<const uint8>(bytes.Data(), size));
        CHECK(cut.ok && !cut.applied && cut.coins == 0);
    }

    CHECK(log.Count() == static_cast<uint32>(bytes.Size()));
}

} // namespace rocks::saved_fields_tests_file
