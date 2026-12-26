#include <Base/Endian.h>
#include <Core/Memory/SystemAllocator.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>

// 스키마 없는 Soft 값 걷기 시험이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.3절
// N1). 손으로 만든 wire로 Record 필드·Optional·Set 원소·Map 키·ValueArray·중첩 Record·Record 목록·
// InstancedStruct 안의 Soft 값을 찾는지, null은 넘기고 Bytes는 opaque로 세는지, 오류를 본다.
using namespace rocks;
namespace object_record_soft_scan_tests_file {

namespace {

// 시험 Record의 schema다(걷기는 schema를 보지 않는다).
constexpr Guid ScanSchema{0x5c4e, 1};
// 시험이 쓰는 Soft 값의 asset이다(A..H).
constexpr usize SoftCount = 8;
// Map 값 U32다(숫자 걷기가 찾는다).
constexpr uint32 MapNumber = 7;

Guid AssetOf(usize index) noexcept {
    return Guid{0xa55e7, index + 1};
}

// 필드 ID다(오름차순).
Guid FieldOf(uint64 index) noexcept {
    return Guid{0xf1e1d, index};
}

uint32 Tag(WireType type) noexcept {
    return static_cast<uint32>(type);
}

// Soft 값 byte다(asset Guid + 경로).
bool AppendSoft(ArchiveWriter& out, usize index) noexcept {
    return out.WriteGuid(AssetOf(index)) && out.WriteString("/Game/Thing");
}

// Soft 값 하나를 담은 Record다(schema·버전 1).
Result<Array<uint8>> SoftRecord(Allocator& allocator, usize index) noexcept {
    ArchiveWriter soft(allocator);
    if (!AppendSoft(soft, index)) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    RecordBuilder record(allocator, ScanSchema, 1);
    if (auto added = record.AddField(FieldOf(1), WireType::SoftObjectReference, soft.View());
        !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return record.Build();
}

// 찾은 Soft 값의 집계다.
struct SoftTally {
    usize byAsset[SoftCount]{};
    usize other = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<void> CountSoft(AssetId asset, StringView path, void* user) noexcept {
    SoftTally& tally = *static_cast<SoftTally*>(user);
    if (tally.fail != ErrorCode::None) {
        return Result<void>::Failure(tally.fail);
    }

    bool known = false;
    for (usize index = 0; index < SoftCount; ++index) {
        if (asset.value == AssetOf(index) && path == StringView("/Game/Thing")) {
            ++tally.byAsset[index];
            known = true;
        }
    }

    tally.other += known ? 0 : 1;
    return Result<void>::Success();
}

// 다시 쓰기 콜백이다: 짝수 번째 asset(A·C·E·G)은 SoftCount만큼 뒤 asset으로, 나머지는 그대로다.
AssetId ShiftEvenAssets(void* user, AssetId asset) noexcept {
    ++*static_cast<usize*>(user);
    for (usize index = 0; index < SoftCount; index += 2) {
        if (asset.value == AssetOf(index)) {
            return AssetId{AssetOf(index + SoftCount)};
        }
    }

    return asset;
}

Result<void> CountAnyNumber(uint32, void* user) noexcept {
    ++*static_cast<usize*>(user);
    return Result<void>::Success();
}

// 모든 자리를 담은 Record다: 0 필드 A, Optional B, Set {C, A}, Map {D → 7}, ValueArray {E},
// 중첩 Record F, Record 목록 [G], InstancedStruct H, Bytes(opaque), null Soft.
Result<Array<uint8>> AllPositions(Allocator& allocator) noexcept {
    using Out = Result<Array<uint8>>;
    RecordBuilder record(allocator, ScanSchema, 1);
    uint64 field = 0;
    auto add = [&](WireType type, Span<const uint8> payload) noexcept {
        return record.AddField(FieldOf(++field), type, payload);
    };

    ArchiveWriter direct(allocator);
    ArchiveWriter optional(allocator);
    ArchiveWriter set(allocator);
    ArchiveWriter map(allocator);
    ArchiveWriter array(allocator);
    ArchiveWriter list(allocator);
    ArchiveWriter null(allocator);
    auto nested = SoftRecord(allocator, 5);
    auto listed = SoftRecord(allocator, 6);
    auto instanced = SoftRecord(allocator, 7);
    if (!nested || !listed || !instanced) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const bool written =
        AppendSoft(direct, 0) && optional.WriteBool(true) &&
        optional.WriteU32(Tag(WireType::SoftObjectReference)) && AppendSoft(optional, 1) &&
        set.WriteU32(Tag(WireType::SoftObjectReference)) && set.WriteU32(2) && AppendSoft(set, 2) &&
        AppendSoft(set, 0) && map.WriteU32(Tag(WireType::SoftObjectReference)) &&
        map.WriteU32(Tag(WireType::U32)) && map.WriteU32(1) && AppendSoft(map, 3) &&
        map.WriteU32(MapNumber) && array.WriteU32(Tag(WireType::SoftObjectReference)) &&
        array.WriteU32(1) && AppendSoft(array, 4) && list.WriteU32(1) &&
        list.WriteU64(listed.Value().Size()) && list.WriteRaw(listed.Value().View()) &&
        null.WriteGuid(Guid{}) && null.WriteString("");
    if (!written) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const uint8 bytes[] = {1, 2, 3, 4};
    const bool added = add(WireType::SoftObjectReference, direct.View()) &&
                       add(WireType::Optional, optional.View()) && add(WireType::Set, set.View()) &&
                       add(WireType::Map, map.View()) && add(WireType::ValueArray, array.View()) &&
                       add(WireType::Record, nested.Value().View()) &&
                       add(WireType::RecordList, list.View()) &&
                       add(WireType::InstancedStruct, instanced.Value().View()) &&
                       add(WireType::Bytes, Span<const uint8>(bytes)) &&
                       add(WireType::SoftObjectReference, null.View());
    if (!added) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return record.Build();
}

// 찾은 Guid 값의 집계다.
struct GuidTally {
    usize count = 0;
    uint64 lowSum = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<void> CountGuid(const Guid& value, void* user) noexcept {
    GuidTally& tally = *static_cast<GuidTally*>(user);
    if (tally.fail != ErrorCode::None) {
        return Result<void>::Failure(tally.fail);
    }

    ++tally.count;
    tally.lowSum += value.low;
    return Result<void>::Success();
}

} // namespace

// Guid 값 걷기(Docs/Design/SparksRelease.ko.md 4.1.1절): 필드·Set 원소·Map 키와 값의 Guid를 찾는다.
// 0과 Soft 값 안의 asset은 넘기지 않는다. 크기가 틀린 값은 CorruptData다.
TEST(ObjectRecord_ScanWireGuids) {
    SystemAllocator allocator;
    {
        ArchiveWriter direct(allocator);
        ArchiveWriter null(allocator);
        ArchiveWriter set(allocator);
        ArchiveWriter map(allocator);
        ArchiveWriter soft(allocator);
        const uint32 wire = Tag(WireType::Guid);
        REQUIRE(direct.WriteGuid(Guid{1, 1}) && null.WriteGuid(Guid{}) && set.WriteU32(wire) &&
                set.WriteU32(1) && set.WriteGuid(Guid{1, 2}) && map.WriteU32(wire) &&
                map.WriteU32(wire) && map.WriteU32(1) && map.WriteGuid(Guid{1, 4}) &&
                map.WriteGuid(Guid{1, 8}) && AppendSoft(soft, 0));
        RecordBuilder record(allocator, ScanSchema, 1);
        REQUIRE(record.AddField(FieldOf(1), WireType::Guid, direct.View()) &&
                record.AddField(FieldOf(2), WireType::Guid, null.View()) &&
                record.AddField(FieldOf(3), WireType::Set, set.View()) &&
                record.AddField(FieldOf(4), WireType::Map, map.View()) &&
                record.AddField(FieldOf(5), WireType::SoftObjectReference, soft.View()));
        auto built = record.Build();
        REQUIRE(built);
        GuidTally tally;
        auto scanned = ScanWireGuids(allocator, Tag(WireType::Record), built.Value().View(),
                                     &CountGuid, &tally);
        REQUIRE(scanned);
        constexpr uint64 EachOnce = 1 + 2 + 4 + 8;
        CHECK(scanned.Value().values == 4 && scanned.Value().opaque == 0);
        CHECK(tally.count == 4 && tally.lowSum == EachOnce);

        // Soft 값 걷기는 Guid 필드를 보지 않는다.
        SoftTally softTally;
        auto softScan = ScanWireSoftReferences(allocator, Tag(WireType::Record),
                                               built.Value().View(), &CountSoft, &softTally);
        REQUIRE(softScan);
        CHECK(softScan.Value().values == 1);

        CHECK(ScanWireGuids(allocator, wire, direct.View(), nullptr, nullptr).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(ScanWireGuids(allocator, wire, Span<const uint8>(direct.View().Data(), 15),
                            &CountGuid, &tally)
                  .Error() == ErrorCode::CorruptData);
        GuidTally failing;
        failing.fail = ErrorCode::Overflow;
        CHECK(ScanWireGuids(allocator, Tag(WireType::Record), built.Value().View(), &CountGuid,
                            &failing)
                  .Error() == ErrorCode::Overflow);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 모든 자리의 Soft 값을 찾는다(Set 원소·Map 키 포함). null은 넘기지 않고 Bytes는 opaque다. 숫자
// 걷기는 같은 Record에서 Map 값 U32 하나만 찾는다(Set·키는 보지 않는다).
TEST(ObjectRecord_ScanWireSoftReferencesAllPositions) {
    SystemAllocator allocator;
    {
        auto record = AllPositions(allocator);
        REQUIRE(record);
        SoftTally tally;
        auto scanned = ScanWireSoftReferences(allocator, Tag(WireType::Record),
                                              record.Value().View(), &CountSoft, &tally);
        REQUIRE(scanned);
        constexpr usize Visits = 9;
        CHECK(scanned.Value().values == Visits);
        CHECK(scanned.Value().opaque == 1);
        CHECK(tally.byAsset[0] == 2);
        for (usize index = 1; index < SoftCount; ++index) {
            CHECK(tally.byAsset[index] == 1);
        }

        CHECK(tally.other == 0);

        usize numbers = 0;
        auto counted = ScanWireNumbers(allocator, Tag(WireType::Record), record.Value().View(),
                                       &CountAnyNumber, &numbers);
        REQUIRE(counted);
        CHECK(counted.Value().numbers == 1);
        CHECK(numbers == 1);

        // 단위 값 입구: Soft 값 하나.
        ArchiveWriter single(allocator);
        REQUIRE(AppendSoft(single, 3));
        SoftTally one;
        auto unit = ScanWireSoftReferences(allocator, Tag(WireType::SoftObjectReference),
                                           single.View(), &CountSoft, &one);
        REQUIRE(unit);
        CHECK(unit.Value().values == 1 && one.byAsset[3] == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 오류: visit null InvalidArgument, 남는 byte가 있는 Soft 값·잘린 Record CorruptData, visit 오류는
// 그대로다.
TEST(ObjectRecord_ScanWireSoftReferencesErrors) {
    SystemAllocator allocator;
    {
        ArchiveWriter single(allocator);
        REQUIRE(AppendSoft(single, 0));
        SoftTally tally;
        CHECK(ScanWireSoftReferences(allocator, Tag(WireType::SoftObjectReference), single.View(),
                                     nullptr, nullptr)
                  .Error() == ErrorCode::InvalidArgument);

        REQUIRE(single.WriteU8(0));
        CHECK(ScanWireSoftReferences(allocator, Tag(WireType::SoftObjectReference), single.View(),
                                     &CountSoft, &tally)
                  .Error() == ErrorCode::CorruptData);

        auto record = AllPositions(allocator);
        REQUIRE(record);
        constexpr usize CutBytes = 3;
        CHECK(ScanWireSoftReferences(
                  allocator, Tag(WireType::Record),
                  Span<const uint8>(record.Value().Data(), record.Value().Size() - CutBytes),
                  &CountSoft, &tally)
                  .Error() == ErrorCode::CorruptData);

        SoftTally failing;
        failing.fail = ErrorCode::Overflow;
        CHECK(ScanWireSoftReferences(allocator, Tag(WireType::Record), record.Value().View(),
                                     &CountSoft, &failing)
                  .Error() == ErrorCode::Overflow);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 다시 쓰기(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G5): 모든 자리(Set 원소·Map 키
// 포함)의 Soft asset을 제자리에서 바꾸고 byte 수·경로·다른 byte는 그대로다. null은 콜백에 넘기지
// 않는다. 바꾼 뒤 걸으면 새 asset이 나오고 옛 짝수 asset은 없다. remap null은 InvalidArgument다.
TEST(ObjectRecord_RewriteWireSoftReferencesAllPositions) {
    SystemAllocator allocator;
    {
        auto record = AllPositions(allocator);
        REQUIRE(record);
        auto before = AllPositions(allocator);
        REQUIRE(before);
        usize asked = 0;
        auto rewritten = RewriteWireSoftReferences(allocator, Tag(WireType::Record),
                                                   record.Value().View(), &ShiftEvenAssets, &asked);
        REQUIRE(rewritten);
        constexpr usize Visits = 9;
        // 짝수 asset 자리: A 둘(필드·Set 원소), C(Set 원소), E(ValueArray), G(Record 목록).
        constexpr usize Shifted = 5;
        CHECK(asked == Visits);
        CHECK(rewritten.Value().rewritten == Shifted);
        CHECK(rewritten.Value().opaque == 1);
        REQUIRE(record.Value().Size() == before.Value().Size());
        usize differing = 0;
        for (usize index = 0; index < record.Value().Size(); ++index) {
            differing += record.Value()[index] != before.Value()[index] ? 1 : 0;
        }

        // 바뀐 byte는 Guid low 칸 안뿐이다(low 차이 SoftCount — 한 byte씩).
        CHECK(differing == Shifted);

        // 다시 걸으면 홀수 asset은 그대로, 짝수 asset 자리는 경로째 다른 값(other)이다.
        SoftTally tally;
        auto scanned = ScanWireSoftReferences(allocator, Tag(WireType::Record),
                                              record.Value().View(), &CountSoft, &tally);
        REQUIRE(scanned);
        CHECK(scanned.Value().values == Visits);
        for (usize index = 0; index < SoftCount; ++index) {
            CHECK(tally.byAsset[index] == (index % 2 == 0 ? 0u : 1u));
        }

        CHECK(tally.other == Shifted);

        // 바꿀 것이 없는 두 번째 다시 쓰기는 byte를 바꾸지 않는다.
        auto again = RewriteWireSoftReferences(allocator, Tag(WireType::Record),
                                               record.Value().View(), &ShiftEvenAssets, &asked);
        REQUIRE(again);
        CHECK(again.Value().rewritten == 0);

        // 단위 값 입구와 오류.
        ArchiveWriter single(allocator);
        REQUIRE(AppendSoft(single, 2));
        Array<uint8> unit(allocator);
        REQUIRE(unit.TryAppend(single.View()));
        auto one = RewriteWireSoftReferences(allocator, Tag(WireType::SoftObjectReference),
                                             unit.View(), &ShiftEvenAssets, &asked);
        REQUIRE(one);
        CHECK(one.Value().rewritten == 1);
        const Guid written{LoadLittleEndian<uint64>(unit.Data()),
                           LoadLittleEndian<uint64>(unit.Data() + sizeof(uint64))};
        CHECK(written == AssetOf(2 + SoftCount));
        CHECK(RewriteWireSoftReferences(allocator, Tag(WireType::SoftObjectReference), unit.View(),
                                        nullptr, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        REQUIRE(unit.TryResize(unit.Size() - 1));
        CHECK(RewriteWireSoftReferences(allocator, Tag(WireType::SoftObjectReference), unit.View(),
                                        &ShiftEvenAssets, &asked)
                  .Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_record_soft_scan_tests_file
