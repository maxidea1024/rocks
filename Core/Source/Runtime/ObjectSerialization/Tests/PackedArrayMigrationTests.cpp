#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/PartialRecord.h>
#include <ObjectSerialization/StructRecord.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "PackedArrayTestSupport.h"

// 옛 버전 struct가 든 묶음 배열의 이관 시험이다(Docs/Design/PackedStructArray.ko.md 4.3절). 이관
// 함수는 지금처럼 온전한 Record를 받고, 결과는 태그형 배열을 읽은 것과 같아야 한다.
using namespace rocks;

namespace packed_array_migration_tests_file {

using namespace packed_array_fixture;

namespace {

uint32 PlateMigrations = 0;
uint32 SpotMigrations = 0;

// 옛 버전은 width에 절반 값을 적었다. 필드를 옮기며 두 배로 만든다. dropOdd면 홀수 번째 호출의
// height를 쓰지 않아 원소마다 구성이 다르다.
Result<Array<uint8>> UpgradePlate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                  Span<const uint8> source, bool dropOdd) noexcept {
    auto reader = RecordReader::Open(allocator, source, type, from, from);
    if (!reader) {
        return Result<Array<uint8>>::Failure(reader.Error());
    }

    const bool drop = dropOdd && PlateMigrations % 2 == 1;
    ++PlateMigrations;
    RecordBuilder builder(allocator, type, to);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<Array<uint8>>::Failure(field.Error());
        }

        if (field.Value().id == HeightId && drop) {
            continue;
        }

        Result<void> added = Result<void>::Success();
        if (field.Value().id == WidthId) {
            auto value = reader.Value().OpenValue(field.Value());
            auto width = value ? value.Value().ReadF32() : Result<float>::Failure(value.Error());
            if (!width) {
                return Result<Array<uint8>>::Failure(width.Error());
            }

            ArchiveWriter doubled(allocator);
            added = doubled.WriteF32(width.Value() * 2.0f);
            if (added) {
                added = builder.AddField(WidthId, WireType::F32, doubled.View());
            }
        } else {
            added =
                builder.AddField(field.Value().id, field.Value().wireType, field.Value().payload);
        }

        if (!added) {
            return Result<Array<uint8>>::Failure(added.Error());
        }
    }

    return builder.Build();
}

Result<Array<uint8>> MigratePlate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                  Span<const uint8> source) noexcept {
    return UpgradePlate(allocator, type, from, to, source, false);
}

Result<Array<uint8>> MigratePlateUnevenly(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                          Span<const uint8> source) noexcept {
    return UpgradePlate(allocator, type, from, to, source, true);
}

// 숫자뿐인 옛 Spot에 문자열 멤버를 더한다. 안쪽 Plate는 옛 버전 그대로 옮긴다(안쪽 이관이 그 뒤에
// 온다).
Result<Array<uint8>> MigrateSpot(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                 Span<const uint8> source) noexcept {
    ++SpotMigrations;
    auto reader = RecordReader::Open(allocator, source, type, from, from);
    if (!reader) {
        return Result<Array<uint8>>::Failure(reader.Error());
    }

    RecordBuilder builder(allocator, type, to);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<Array<uint8>>::Failure(field.Error());
        }

        if (auto added =
                builder.AddField(field.Value().id, field.Value().wireType, field.Value().payload);
            !added) {
            return Result<Array<uint8>>::Failure(added.Error());
        }
    }

    ArchiveWriter label(allocator);
    auto written = label.WriteString("이관");
    if (written) {
        written = builder.AddField(LabelId, WireType::String, label.View());
    }

    return written ? builder.Build() : Result<Array<uint8>>::Failure(written.Error());
}

// 결과의 버전을 올리지 않는 잘못된 이관이다.
Result<Array<uint8>> MigrateNothing(Allocator& allocator, TypeId, uint32, uint32,
                                    Span<const uint8> source) noexcept {
    Array<uint8> copy(allocator);
    auto appended = copy.TryAppend(source);
    return appended ? Result<Array<uint8>>::Success(Move(copy))
                    : Result<Array<uint8>>::Failure(appended.Error());
}

// 로드 옵션의 override가 타입의 함수보다 먼저다.
Result<Array<uint8>> OverridePlate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                   Span<const uint8> source, void* user) noexcept {
    if (type != PlateId) {
        return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
    }

    ++*static_cast<uint32*>(user);
    return UpgradePlate(allocator, type, from, to, source, false);
}

void PlateSample(PackedSample& sample, uint32 count) noexcept {
    sample.Need(sample.layout.Begin(PlateId, 1));
    sample.Need(sample.layout.AddLeaf(WidthId, WireType::F32));
    sample.Need(sample.layout.AddLeaf(HeightId, WireType::F32));
    sample.Need(sample.layout.Finish());
    for (uint32 index = 0; index < count; ++index) {
        sample.Need(sample.rows.WriteF32(static_cast<float>(index) + 1.0f));
        sample.Need(sample.rows.WriteF32(static_cast<float>(index) + 0.5f));
    }
}

void SpotSample(PackedSample& sample, uint32 count) noexcept {
    sample.Need(sample.layout.Begin(SpotId, 1));
    sample.Need(sample.layout.AddLeaf(CountId, WireType::U32));
    sample.Need(sample.layout.BeginStruct(PlateFieldId, PlateId, 1));
    sample.Need(sample.layout.AddLeaf(WidthId, WireType::F32));
    sample.Need(sample.layout.EndStruct());
    sample.Need(sample.layout.AddLeaf(OnceId, WireType::U32));
    sample.Need(sample.layout.Finish());
    for (uint32 index = 0; index < count; ++index) {
        sample.Need(sample.rows.WriteU32(index + 40));
        sample.Need(sample.rows.WriteF32(static_cast<float>(index) + 1.0f));
        sample.Need(sample.rows.WriteU32(index + 70));
    }
}

// 두 형식을 읽어 다시 저장한 결과가 같고 성공했는지다.
bool SameAsTagged(Allocator& allocator, Fixture& fixture, PackedSample& sample, uint32 count,
                  Guid field, bool inner = false,
                  const ObjectGraphLoadOptions& options = {}) noexcept {
    const Array<uint8> packed = sample.Packed(count);
    const Array<uint8> tagged = sample.Tagged(count);
    auto packedGraph = HolderGraph(allocator, field, WireType::PackedRecords, packed.View(), inner);
    auto taggedGraph = HolderGraph(allocator, field, WireType::RecordList, tagged.View(), inner);
    if (!sample.ok || !packedGraph || !taggedGraph) {
        return false;
    }

    PlateMigrations = 0;
    auto fromPacked = LoadAndSave(allocator, fixture, packedGraph.Value().View(), options);
    PlateMigrations = 0;
    auto fromTagged = LoadAndSave(allocator, fixture, taggedGraph.Value().View(), options);
    return fromPacked && SameOutcome(fromPacked, fromTagged);
}

} // namespace

// 바깥만, 안쪽만, 둘 다 옛 버전인 배열이 태그형과 같은 값이 된다. 이관은 원소마다 한 번이고 적용
// 단계는 다시 부르지 않는다.
TEST(PackedArrayMigration_UpgradesOuterAndInnerStructs) {
    SystemAllocator allocator;
    FixtureOptions outer;
    outer.spotVersion = 2;
    outer.spotMigrate = &MigrateSpot;
    FixtureOptions inner;
    inner.plateVersion = 2;
    inner.plateMigrate = &MigratePlate;
    FixtureOptions both = outer;
    both.plateVersion = 2;
    both.plateMigrate = &MigratePlate;
    for (const FixtureOptions& options : {outer, inner, both}) {
        Fixture fixture(allocator, options);
        REQUIRE(fixture.ok);
        {
            PackedSample spots(allocator);
            SpotSample(spots, 3);
            CHECK(SameAsTagged(allocator, fixture, spots, 3, SpotsId));
            const Array<uint8> packed = spots.Packed(3);
            auto graph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, packed.View());
            REQUIRE(graph);
            PlateMigrations = 0;
            SpotMigrations = 0;
            const bool upgradesInner = options.plateVersion == 2;
            const bool upgradesOuter = options.spotVersion == 2;
            CHECK(
                WithLoaded(allocator, fixture, graph.Value().View(), {}, [&](const Holder& holder) {
                    const Spot& spot = holder.spots[2];
                    return holder.spots.Size() == 3 && spot.count == 42 && spot.once == 72 &&
                           spot.plate.height == 2.0f &&
                           spot.plate.width == (upgradesInner ? 6.0f : 3.0f) &&
                           (spot.label.View() == StringView("이관")) == upgradesOuter;
                }));
            // 바깥 이관이 문자열을 더하면 묶을 수 없어 처음부터 다시 부른다(이관은 순수 함수다).
            CHECK(PlateMigrations == (upgradesInner ? (upgradesOuter ? 4u : 3u) : 0u));
            CHECK(SpotMigrations == (upgradesOuter ? 4u : 0u));
        }

        CHECK(fixture.Close());
    }
}

// 구성이 원소마다 달라지는 이관은 RecordList로 모여 없는 멤버가 기본값으로 남는다. struct 안의
// 배열, 원소 하나, 로드 옵션의 이관도 태그형과 같다.
TEST(PackedArrayMigration_UnevenResultsAndNestedArrays) {
    SystemAllocator allocator;
    FixtureOptions uneven;
    uneven.plateVersion = 2;
    uneven.plateMigrate = &MigratePlateUnevenly;
    FixtureOptions plain;
    plain.plateVersion = 2;
    Fixture fixture(allocator, uneven);
    Fixture overridden(allocator, plain);
    REQUIRE(fixture.ok && overridden.ok);
    {
        PackedSample plates(allocator);
        PlateSample(plates, 5);
        const Array<uint8> packed = plates.Packed(5);
        auto graph = HolderGraph(allocator, PlatesId, WireType::PackedRecords, packed.View());
        REQUIRE(plates.ok && graph);
        PlateMigrations = 0;
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), {}, [](const Holder& holder) {
            usize defaults = 0;
            for (const Plate& plate : holder.plates) {
                defaults += plate.height == 2.0f;
            }

            return holder.plates.Size() == 5 && holder.plates[4].width == 10.0f && defaults >= 2 &&
                   defaults <= 3;
        }));

        uint32 calls = 0;
        ObjectGraphLoadOptions options;
        options.migrateStruct = &OverridePlate;
        options.migrationUser = &calls;
        CHECK(SameAsTagged(allocator, overridden, plates, 5, PlatesId, false, options));
        CHECK(calls == 10);
        CHECK(SameAsTagged(allocator, overridden, plates, 5, PlatesId, true, options));
        PackedSample one(allocator);
        PlateSample(one, 1);
        CHECK(SameAsTagged(allocator, overridden, one, 1, PlatesId, true, options));
        // 이관 함수가 없으면 읽지 않는다.
        auto missing = LoadAndSave(allocator, overridden, graph.Value().View());
        CHECK(!missing && missing.Error() == ErrorCode::Unsupported);
    }

    CHECK(fixture.Close());
    CHECK(overridden.Close());
}

// 이관 결과가 지금 버전이 아니면 거부하고, 보관 한도는 모은 값의 크기로 센다. 복제에서 건너뛰는
// 멤버는 이관 뒤에도 기본값이다.
TEST(PackedArrayMigration_ChecksResultsAndLimits) {
    SystemAllocator allocator;
    FixtureOptions broken;
    broken.plateVersion = 2;
    broken.plateMigrate = &MigrateNothing;
    FixtureOptions upgrade;
    upgrade.plateVersion = 2;
    upgrade.plateMigrate = &MigratePlate;
    Fixture brokenFixture(allocator, broken);
    Fixture fixture(allocator, upgrade);
    REQUIRE(brokenFixture.ok && fixture.ok);
    {
        constexpr uint32 Count = 2000;
        PackedSample plates(allocator);
        PlateSample(plates, Count);
        const Array<uint8> packed = plates.Packed(Count);
        auto graph = HolderGraph(allocator, PlatesId, WireType::PackedRecords, packed.View());
        REQUIRE(plates.ok && graph);
        auto refused = LoadAndSave(allocator, brokenFixture, graph.Value().View());
        CHECK(!refused && refused.Error() == ErrorCode::Unsupported);

        // 원소마다 Record를 보관하면 200 KB 안팎이다. 모은 값은 원소마다 8 byte다.
        ObjectGraphLoadOptions options;
        options.limits.maxMigrationBytes = 20 * 1024;
        CHECK(
            WithLoaded(allocator, fixture, graph.Value().View(), options, [](const Holder& holder) {
                return holder.plates.Size() == Count &&
                       holder.plates[Count - 1].width == 2.0f * Count;
            }));
        options.limits.maxMigrationBytes = 8 * 1024;
        auto large = LoadAndSave(allocator, fixture, graph.Value().View(), options);
        CHECK(!large && large.Error() == ErrorCode::CapacityExceeded);

        PackedSample spots(allocator);
        SpotSample(spots, 2);
        ObjectGraphLoadOptions duplicate;
        duplicate.policy.skippedFlags = static_cast<uint32>(FieldFlags::DuplicateTransient);
        CHECK(SameAsTagged(allocator, fixture, spots, 2, SpotsId, false, duplicate));
        const Array<uint8> spotBytes = spots.Packed(2);
        auto spotGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, spotBytes.View());
        REQUIRE(spotGraph);
        CHECK(WithLoaded(allocator, fixture, spotGraph.Value().View(), duplicate,
                         [](const Holder& holder) {
                             return holder.spots[1].once == 10 && holder.spots[1].count == 41;
                         }));

        // 건너뛰는 멤버의 값은 이관 뒤에도 검증한다(uint16 멤버에 70000).
        PackedSample wide(allocator);
        wide.Need(wide.layout.Begin(SpotId, 1));
        wide.Need(wide.layout.AddLeaf(OnceId, WireType::U32));
        wide.Need(wide.layout.BeginStruct(PlateFieldId, PlateId, 1));
        wide.Need(wide.layout.AddLeaf(WidthId, WireType::F32));
        wide.Need(wide.layout.EndStruct());
        wide.Need(wide.layout.Finish());
        wide.Need(wide.rows.WriteU32(70000));
        wide.Need(wide.rows.WriteF32(1.0f));
        const Array<uint8> wideBytes = wide.Packed(1);
        const Array<uint8> wideTagged = wide.Tagged(1);
        auto wideGraph = HolderGraph(allocator, SpotsId, WireType::PackedRecords, wideBytes.View());
        auto taggedGraph = HolderGraph(allocator, SpotsId, WireType::RecordList, wideTagged.View());
        REQUIRE(wide.ok && wideGraph && taggedGraph);
        for (Span<const uint8> source : {wideGraph.Value().View(), taggedGraph.Value().View()}) {
            auto loaded = LoadAndSave(allocator, fixture, source, duplicate);
            CHECK(!loaded && loaded.Error() == ErrorCode::Overflow);
        }

        // 원소 누계와 원소 메모리 한도를 넘으면 이관 함수를 한 번도 부르지 않는다.
        PlateMigrations = 0;
        ObjectGraphLoadOptions few;
        few.limits.maxTotalElements = Count - 1;
        auto many = LoadAndSave(allocator, fixture, graph.Value().View(), few);
        CHECK(!many && many.Error() == ErrorCode::CapacityExceeded && PlateMigrations == 0);
        PackedSample sparse(allocator);
        sparse.Need(sparse.layout.Begin(SpotId, 1));
        sparse.Need(sparse.layout.BeginStruct(PlateFieldId, PlateId, 1));
        sparse.Need(sparse.layout.AddLeaf(WidthId, WireType::F32));
        sparse.Need(sparse.layout.EndStruct());
        sparse.Need(sparse.layout.Finish());
        for (uint32 index = 0; index < Count; ++index) {
            sparse.Need(sparse.rows.WriteF32(1.0f));
        }

        const Array<uint8> sparseBytes = sparse.Packed(Count);
        auto sparseGraph =
            HolderGraph(allocator, SpotsId, WireType::PackedRecords, sparseBytes.View());
        REQUIRE(sparse.ok && sparseGraph);
        ObjectGraphLoadOptions narrow;
        narrow.limits.maxBytes = Count * sizeof(Spot) / 4;
        CHECK(WithLoaded(allocator, fixture, sparseGraph.Value().View(), narrow,
                         [](const Holder& holder) { return holder.spots.Size() == Count; }));
        CHECK(PlateMigrations == Count);
        PlateMigrations = 0;
        narrow.limits.maxBytes -= 1;
        auto inflated = LoadAndSave(allocator, fixture, sparseGraph.Value().View(), narrow);
        CHECK(!inflated && inflated.Error() == ErrorCode::CapacityExceeded && PlateMigrations == 0);
    }

    CHECK(brokenFixture.Close());
    CHECK(fixture.Close());
}

// 레벨 한도(LevelAssets MakeLevelGraphLimits)가 배열 원소 수 한도(MaxArrayElements)까지 찬 배열의
// 이관을 담는다. 청구는 원소 수에 비례하므로 원소 수와 한도를 똑같이 1/1024로 줄여 본다.
TEST(PackedArrayMigration_LevelLimitsHoldTheLargestArray) {
    constexpr uint32 Scale = 1024;
    constexpr uint32 Count = (1u << 24) / Scale;
    SystemAllocator allocator;
    FixtureOptions upgrade;
    upgrade.plateVersion = 2;
    upgrade.plateMigrate = &MigratePlate;
    Fixture fixture(allocator, upgrade);
    REQUIRE(fixture.ok);
    {
        ObjectGraphLoadOptions level;
        level.limits.maxTotalFields = (1u << 24) / Scale;
        level.limits.maxTotalElements = (1u << 26) / Scale;
        level.limits.maxBytes = (usize{1} << 30) / Scale;
        level.limits.maxValueBytes = (usize{256} << 20) / Scale;
        level.limits.maxMigrationBytes = (usize{256} << 20) / Scale;
        level.limits.maxWork =
            8 * ((uint64{1} << 24) + (uint64{1} << 26) + (uint64{1} << 30)) / Scale;
        PackedSample plates(allocator);
        PlateSample(plates, Count);
        const Array<uint8> packed = plates.Packed(Count);
        auto graph = HolderGraph(allocator, PlatesId, WireType::PackedRecords, packed.View());
        REQUIRE(plates.ok && graph);
        PlateMigrations = 0;
        CHECK(WithLoaded(allocator, fixture, graph.Value().View(), level, [](const Holder& holder) {
            return holder.plates.Size() == Count && holder.plates[Count - 1].width == 2.0f * Count;
        }));
        CHECK(PlateMigrations == Count);
    }

    CHECK(fixture.Close());
}

// 이관의 모든 할당 자리에서 실패해도 남는 것이 없다(묶음으로 모으는 길과 RecordList로 모으는 길).
TEST(PackedArrayMigration_AllocationFailuresRollBack) {
    SystemAllocator allocator;
    for (RecordMigration migrate : {&MigratePlate, &MigratePlateUnevenly}) {
        FixtureOptions options;
        options.plateVersion = 2;
        options.plateMigrate = migrate;
        Fixture fixture(allocator, options);
        REQUIRE(fixture.ok);
        {
            PackedSample plates(allocator);
            PlateSample(plates, 3);
            const Array<uint8> packed = plates.Packed(3);
            auto graph = HolderGraph(allocator, PlatesId, WireType::PackedRecords, packed.View());
            REQUIRE(plates.ok && graph);
            test::NFailAllocator failure(allocator);
            PlateMigrations = 0;
            REQUIRE(LoadAndSave(failure, fixture, graph.Value().View()));
            const uint64 attempts = failure.Attempts();
            const auto baseline = allocator.Stats().liveAllocations;
            bool clean = attempts != 0;
            for (uint64 index = 1; index <= attempts; ++index) {
                PlateMigrations = 0;
                failure.FailOnAttempt(index);
                auto loaded = LoadAndSave(failure, fixture, graph.Value().View());
                clean = clean && !loaded && loaded.Error() == ErrorCode::OutOfMemory &&
                        allocator.Stats().liveAllocations == baseline;
            }

            CHECK(clean);
        }

        CHECK(fixture.Close());
    }
}

// 독립 struct 값과 부분 Record의 문맥도 묶음과 그 이관을 그래프와 같게 읽는다.
TEST(PackedArrayMigration_StructAndPartialRecordsMatchTheGraph) {
    SystemAllocator allocator;
    FixtureOptions upgrade;
    upgrade.plateVersion = 2;
    upgrade.plateMigrate = &MigratePlate;
    for (const FixtureOptions& options : {FixtureOptions{}, upgrade}) {
        Fixture fixture(allocator, options);
        REQUIRE(fixture.ok);
        const float scale = options.plateVersion == 2 ? 2.0f : 1.0f;
        {
            PackedSample plates(allocator);
            PlateSample(plates, 4);
            const Array<uint8> packed = plates.Packed(4);
            RecordBuilder inner(allocator, InnerId, 1);
            REQUIRE(inner.AddField(ItemsId, WireType::PackedRecords, packed.View()));
            auto innerRecord = inner.Build();
            RecordBuilder holder(allocator, HolderId, 1);
            REQUIRE(holder.AddField(PlatesId, WireType::PackedRecords, packed.View()));
            auto holderRecord = holder.Build();
            REQUIRE(plates.ok && innerRecord && holderRecord);
            ObjectRegistry objects(allocator, fixture.types, {0x50414b, 9});
            {
                auto lease = fixture.types.AcquireValueType(InnerId, TypeKind::Struct);
                REQUIRE(lease);
                Inner value(allocator);
                CHECK(LoadStructRecord(allocator, objects, objects.OwnerAccess(),
                                       innerRecord.Value().View(), lease.Value(), &value));
                CHECK(value.items.Size() == 4 && value.items[3].width == 4.0f * scale &&
                      value.items[3].height == 3.5f);

                ConstructionContext transaction(objects, objects.OwnerAccess());
                auto staged = transaction.Create<Holder>(HolderId);
                REQUIRE(staged);
                // 이 Record에는 참조가 없다.
                PartialRecordReferences references;
                references.resolve = [](uint32, bool, void*) noexcept {
                    return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
                };
                CHECK(ApplyPartialRecord(allocator, transaction, staged.Value(),
                                         holderRecord.Value().View(), references));
                auto borrowed = transaction.Get<Holder>(staged.Value());
                REQUIRE(borrowed);
                CHECK(borrowed.Value()->plates.Size() == 4 &&
                      borrowed.Value()->plates[3].width == 4.0f * scale);
            }

            REQUIRE(objects.Shutdown(objects.OwnerAccess()));
        }

        CHECK(fixture.Close());
    }
}

} // namespace packed_array_migration_tests_file
