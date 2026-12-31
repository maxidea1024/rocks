#include "PackedArrayTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/PropertyBagTypes.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/PropertyBagWire.h>
#include <TestSupport/NFailAllocator.h>

// 저장된 byte를 스키마 없이 걷는 함수와 SameWireValue가 묶음 배열을 다루는지 본다(Docs/Design/
// PackedStructArray.ko.md 4.5·6.3절).
using namespace rocks;

namespace packed_array_walk_tests_file {

using namespace packed_array_fixture;

namespace {

constexpr uint32 Tag(WireType wire) noexcept {
    return static_cast<uint32>(wire);
}

// 중첩 struct가 있는 원소들이다. 값의 byte에 참조 번호나 Guid로 읽힐 수 있는 수가 들어 있다.
void FillSpots(PackedSample& sample, uint32 count, float width = 1.0f) noexcept {
    sample.Need(sample.layout.Begin(SpotId, 1));
    sample.Need(sample.layout.AddLeaf(CountId, WireType::U32));
    sample.Need(sample.layout.BeginStruct(PlateFieldId, PlateId, 1));
    sample.Need(sample.layout.AddLeaf(WidthId, WireType::F32));
    sample.Need(sample.layout.EndStruct());
    sample.Need(sample.layout.Finish());
    for (uint32 index = 0; index < count; ++index) {
        sample.Need(sample.rows.WriteU32(index + 1));
        sample.Need(sample.rows.WriteF32(width + static_cast<float>(index)));
    }
}

// field 하나를 담은 Record다.
Array<uint8> RecordOf(Allocator& allocator, TypeId type, Guid field, WireType wire,
                      Span<const uint8> payload) noexcept {
    RecordBuilder builder(allocator, type, 1);
    auto added = builder.AddField(field, wire, payload);
    auto built = builder.Build();
    return added && built ? Move(built.Value()) : Array<uint8>(allocator);
}

struct Seen {
    usize spots = 0;
    usize plates = 0;
    usize others = 0;
    // 넘긴 Record byte의 순서 있는 합이다.
    uint64 sum = 0;
    ErrorCode fail = ErrorCode::None;
};

Result<void> See(void* user, Guid type, Span<const uint8> record) noexcept {
    Seen& seen = *static_cast<Seen*>(user);
    seen.spots += type == SpotId ? 1 : 0;
    seen.plates += type == PlateId ? 1 : 0;
    seen.others += type == SpotId || type == PlateId ? 0 : 1;
    if (type == SpotId || type == PlateId) {
        for (const uint8 value : record) {
            seen.sum = seen.sum * 1099511628211ull + value + 1;
        }
    }

    return seen.fail == ErrorCode::None ? Result<void>::Success()
                                        : Result<void>::Failure(seen.fail);
}

bool WantsPlate(void*, Guid type) noexcept {
    return type == PlateId;
}

bool WantsLink(void*, Guid type) noexcept {
    return type == LinkId;
}

Result<void> SeeWritable(void*, Guid, Span<uint8>) noexcept {
    return Result<void>::Success();
}

Result<uint32> Renumber(uint32 value, void*) noexcept {
    return Result<uint32>::Success(value + 1);
}

} // namespace

// 숫자만 담은 묶음에는 참조·Guid·Soft·문구가 없다. 볼 수 없는 자리로 세지 않고, 머리가 손상되면
// 다른 wire처럼 CorruptData다.
TEST(PackedArrayWalk_ValueWalksFindNothingAndCheckTheHeader) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.ok);
    {
        PackedSample sample(allocator);
        FillSpots(sample, 3);
        const Array<uint8> packed = sample.Packed(3);
        Array<uint8> holder =
            RecordOf(allocator, HolderId, SpotsId, WireType::PackedRecords, packed.View());
        REQUIRE(sample.ok && !holder.IsEmpty());
        Array<uint8> damagedBytes(allocator);
        REQUIRE(damagedBytes.TryAppend(packed.View()));
        damagedBytes[0] = 9;
        Array<uint8> damaged =
            RecordOf(allocator, HolderId, SpotsId, WireType::PackedRecords, damagedBytes.View());
        REQUIRE(!damaged.IsEmpty());

        const uint32 wire = Tag(WireType::Record);
        const auto number = [](uint32, void*) noexcept { return Result<void>::Success(); };
        const auto soft = [](AssetId, StringView, void*) noexcept {
            return Result<void>::Success();
        };
        const auto guid = [](const Guid&, void*) noexcept { return Result<void>::Success(); };
        const auto text = [](void*, const TextWireValue&) noexcept {
            return Result<void>::Success();
        };
        auto numbers = ScanWireNumbers(allocator, wire, holder.View(), number, nullptr);
        auto softs = ScanWireSoftReferences(allocator, wire, holder.View(), soft, nullptr);
        auto guids = ScanWireGuids(allocator, wire, holder.View(), guid, nullptr);
        auto texts = ScanWireTexts(allocator, wire, holder.View(), text, nullptr);
        REQUIRE(numbers && softs && guids && texts);
        CHECK(numbers.Value().numbers == 0 && numbers.Value().opaque == 0);
        CHECK(softs.Value().values == 0 && softs.Value().opaque == 0);
        CHECK(guids.Value().values == 0 && guids.Value().opaque == 0);
        CHECK(texts.Value().visited == 0 && texts.Value().opaque == 0);
        CHECK(ScanWireNumbers(allocator, wire, damaged.View(), number, nullptr).Error() ==
              ErrorCode::CorruptData);
        CHECK(ScanWireGuids(allocator, wire, damaged.View(), guid, nullptr).Error() ==
              ErrorCode::CorruptData);

        // 스키마를 따라 걷는 참조 바꾸기도 TypeMismatch가 아니다. 숫자 1·2·3은 그대로다.
        Array<uint8> before(allocator);
        REQUIRE(before.TryAppend(holder.View()));
        auto rewritten =
            RewriteRecordReferences(allocator, fixture.types, holder.View(), &Renumber, nullptr);
        REQUIRE(rewritten);
        CHECK(rewritten.Value().unknownMembers == 0 && rewritten.Value().versionMismatches == 0);
        CHECK(test::graph::SameBytes(before.View(), holder.View()));
        CHECK(RewriteRecordReferences(allocator, fixture.types, damaged.View(), &Renumber, nullptr)
                  .Error() == ErrorCode::CorruptData);

        // 정적 배열 필드는 묶음을 받지 않는다.
        Array<uint8> fixed =
            RecordOf(allocator, HolderId, FixedId, WireType::PackedRecords, packed.View());
        CHECK(RewriteRecordReferences(allocator, fixture.types, fixed.View(), &Renumber, nullptr)
                  .Error() == ErrorCode::TypeMismatch);
    }

    CHECK(fixture.Close());
}

// Record를 읽는 걷기는 묶음의 원소와 그 안의 struct를 태그형과 같은 byte·같은 순서로 넘긴다. 찾는
// struct가 구성에 없으면 펼치지 않는다. Record를 고치는 걷기에는 볼 수 없는 자리다.
TEST(PackedArrayWalk_RecordScanExpandsWantedStructs) {
    SystemAllocator allocator;
    {
        PackedSample sample(allocator);
        FillSpots(sample, 3);
        const Array<uint8> packed = sample.Packed(3);
        const Array<uint8> tagged = sample.Tagged(3);
        REQUIRE(sample.ok);
        Array<uint8> packedHolder =
            RecordOf(allocator, HolderId, SpotsId, WireType::PackedRecords, packed.View());
        Array<uint8> taggedHolder =
            RecordOf(allocator, HolderId, SpotsId, WireType::RecordList, tagged.View());
        REQUIRE(!packedHolder.IsEmpty() && !taggedHolder.IsEmpty());
        const uint32 wire = Tag(WireType::Record);
        for (const WireRecordWants wants : {WireRecordWants{nullptr}, WireRecordWants{&WantsPlate},
                                            WireRecordWants{&WantsLink}}) {
            Seen fromPacked;
            Seen fromTagged;
            auto first =
                ScanWireRecords(allocator, wire, packedHolder.View(), &See, &fromPacked, wants);
            auto second =
                ScanWireRecords(allocator, wire, taggedHolder.View(), &See, &fromTagged, wants);
            REQUIRE(first && second);
            CHECK(first.Value().visited == second.Value().visited && first.Value().opaque == 0);
            CHECK(fromPacked.sum == fromTagged.sum && fromPacked.others == fromTagged.others);
            CHECK(fromPacked.spots == (wants == nullptr ? 3u : 0u));
            CHECK(fromPacked.plates == (wants == &WantsLink ? 0u : 3u));
        }

        // 찾는 struct가 없으면 원소를 펼치지 않는다. 할당 수가 원소 수를 따르지 않는다.
        Seen failing{.fail = ErrorCode::Overflow};
        CHECK(
            ScanWireRecords(allocator, Tag(WireType::PackedRecords), packed.View(), &See, &failing)
                .Error() == ErrorCode::Overflow);
        PackedSample large(allocator);
        FillSpots(large, 300);
        const Array<uint8> largePacked = large.Packed(300);
        REQUIRE(large.ok);
        uint64 attempts[2] = {};
        const Span<const uint8> sources[] = {packed.View(), largePacked.View()};
        for (usize index = 0; index < 2; ++index) {
            test::NFailAllocator counted(allocator);
            CHECK(ScanWireRecords(counted, Tag(WireType::PackedRecords), sources[index], &See,
                                  &failing, &WantsLink));
            attempts[index] = counted.Attempts();
        }

        CHECK(attempts[0] == attempts[1]);

        auto rewritten =
            RewriteWireRecords(allocator, wire, packedHolder.View(), &SeeWritable, nullptr);
        REQUIRE(rewritten);
        CHECK(rewritten.Value().visited == 1 && rewritten.Value().opaque == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

namespace {

enum class Place : uint8 {
    Field,
    Record,
    List,
    Map,
    Optional,
    Instanced,
    InstancedArray,
    Bag
};

constexpr Place Places[] = {Place::Field,    Place::Record,    Place::List,           Place::Map,
                            Place::Optional, Place::Instanced, Place::InstancedArray, Place::Bag};

// 배열 값 하나를 place 모양의 컨테이너에 담은 필드 값이다. head는 컨테이너가 따로 가진 값(Map 키,
// 묶음 서술 ID)이다.
Array<uint8> Placed(Allocator& allocator, Place place, WireType array, Span<const uint8> payload,
                    uint32& wire, uint32 head = 7) noexcept {
    ArchiveWriter out(allocator);
    Array<uint8> inner = RecordOf(allocator, InnerId, ItemsId, array, payload);
    const uint32 record = Tag(WireType::Record);
    bool ok = !inner.IsEmpty();
    const auto slot = [&]() noexcept {
        return out.WriteU64(inner.Size()) && out.WriteRaw(inner.View());
    };
    switch (place) {
    case Place::Field:
        wire = Tag(array);
        ok = ok && out.WriteRaw(payload);
        break;
    case Place::Record:
        wire = record;
        ok = ok && out.WriteRaw(inner.View());
        break;
    case Place::List:
        wire = Tag(WireType::RecordList);
        ok = ok && out.WriteU32(2) && slot() && slot();
        break;
    case Place::Map:
        wire = Tag(WireType::Map);
        ok = ok && out.WriteU32(Tag(WireType::U32)) && out.WriteU32(record) && out.WriteU32(1) &&
             out.WriteU32(head) && slot();
        break;
    case Place::Optional:
        wire = Tag(WireType::Optional);
        ok = ok && out.WriteBool(true) && out.WriteU32(record) && out.WriteRaw(inner.View());
        break;
    case Place::Instanced:
        wire = Tag(WireType::InstancedStruct);
        ok = ok && out.WriteRaw(inner.View());
        break;
    case Place::InstancedArray:
        wire = Tag(WireType::ValueArray);
        ok = ok && out.WriteU32(Tag(WireType::InstancedStruct)) && out.WriteU32(2) && slot() &&
             out.WriteU64(0);
        break;
    case Place::Bag: {
        wire = Tag(WireType::PropertyBag);
        auto writer = PropertyBagWireWriter::Begin(out, false, PropertyBagFormatVersion, 1);
        PropertyBagWireDesc desc;
        desc.id = Guid{1, head};
        desc.name = StringView("items");
        ok = ok && writer && writer.Value().AddDesc(desc) && out.WriteRaw(inner.View()) &&
             writer.Value().End();
        break;
    }
    }

    return ok ? out.TakeBytes() : Array<uint8>(allocator);
}

} // namespace

// 같은 배열을 한쪽만 묶었으면 컨테이너 안쪽이라도 같은 값이다. 값·원소 수·컨테이너 자신의 값이
// 다르면 다르다.
TEST(PackedArrayWalk_SameWireValueSeesThroughContainers) {
    SystemAllocator allocator;
    {
        PackedSample sample(allocator);
        PackedSample changed(allocator);
        FillSpots(sample, 3);
        FillSpots(changed, 3, 1.5f);
        const Array<uint8> packed = sample.Packed(3);
        const Array<uint8> tagged = sample.Tagged(3);
        const Array<uint8> otherTagged = changed.Tagged(3);
        const Array<uint8> otherPacked = changed.Packed(3);
        PackedSample shorter(allocator);
        FillSpots(shorter, 2);
        const Array<uint8> fewer = shorter.Tagged(2);
        REQUIRE(sample.ok && changed.ok && shorter.ok);
        const auto same = [&](Place place, WireType leftWire, const Array<uint8>& left,
                              WireType rightWire, const Array<uint8>& right,
                              uint32 rightHead = 7) noexcept {
            uint32 first = 0;
            uint32 second = 0;
            const Array<uint8> a = Placed(allocator, place, leftWire, left.View(), first);
            const Array<uint8> b =
                Placed(allocator, place, rightWire, right.View(), second, rightHead);
            auto forward = SameWireValue(allocator, first, a.View(), second, b.View());
            auto backward = SameWireValue(allocator, second, b.View(), first, a.View());
            // 2는 오류이거나 방향에 따라 답이 다름이다.
            return a.IsEmpty() || b.IsEmpty() || !forward || !backward ||
                           forward.Value() != backward.Value()
                       ? 2
                       : (forward.Value() ? 1 : 0);
        };
        for (const Place place : Places) {
            constexpr WireType Packed = WireType::PackedRecords;
            constexpr WireType List = WireType::RecordList;
            CHECK(same(place, Packed, packed, List, tagged) == 1);
            CHECK(same(place, Packed, packed, Packed, packed) == 1);
            CHECK(same(place, List, tagged, List, tagged) == 1);
            CHECK(same(place, Packed, packed, List, otherTagged) == 0);
            CHECK(same(place, Packed, packed, Packed, otherPacked) == 0);
            CHECK(same(place, List, tagged, List, otherTagged) == 0);
            CHECK(same(place, Packed, packed, List, fewer) == 0);
        }

        // Map 키와 묶음 서술이 다르면 안의 배열이 같아도 다르다.
        CHECK(same(Place::Map, WireType::PackedRecords, packed, WireType::RecordList, tagged, 8) ==
              0);
        CHECK(same(Place::Bag, WireType::PackedRecords, packed, WireType::RecordList, tagged, 8) ==
              0);

        // 배열이 아닌 값은 byte와 tag가 모두 같아야 한다.
        const uint8 one[] = {1, 0, 0, 0};
        const uint8 two[] = {2, 0, 0, 0};
        const uint32 number = Tag(WireType::U32);
        auto equal = SameWireValue(allocator, number, one, number, one);
        auto different = SameWireValue(allocator, number, one, number, two);
        auto retyped = SameWireValue(allocator, number, one, Tag(WireType::F32), one);
        REQUIRE(equal && different && retyped);
        CHECK(equal.Value() && !different.Value() && !retyped.Value());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 손상된 값은 "다르다"가 아니라 오류다. 할당 실패도 남는 것 없이 알린다.
TEST(PackedArrayWalk_SameWireValueReportsDamageAndAllocationFailures) {
    SystemAllocator allocator;
    {
        PackedSample sample(allocator);
        FillSpots(sample, 3);
        const Array<uint8> packed = sample.Packed(3);
        const Array<uint8> tagged = sample.Tagged(3);
        REQUIRE(sample.ok);
        const uint32 packedWire = Tag(WireType::PackedRecords);
        const uint32 listWire = Tag(WireType::RecordList);
        for (usize size = 0; size < packed.Size(); ++size) {
            CHECK(SameWireValue(allocator, packedWire, packed.View().Slice(0, size), listWire,
                                tagged.View())
                      .Error() == ErrorCode::CorruptData);
        }

        for (usize size = 0; size < tagged.Size(); ++size) {
            CHECK(SameWireValue(allocator, packedWire, packed.View(), listWire,
                                tagged.View().Slice(0, size))
                      .Error() == ErrorCode::CorruptData);
        }

        uint32 wire = 0;
        const Array<uint8> left =
            Placed(allocator, Place::Map, WireType::PackedRecords, packed.View(), wire);
        const Array<uint8> right =
            Placed(allocator, Place::Map, WireType::RecordList, tagged.View(), wire);
        REQUIRE(!left.IsEmpty() && !right.IsEmpty());
        test::NFailAllocator failure(allocator);
        REQUIRE(SameWireValue(failure, wire, left.View(), wire, right.View()));
        const uint64 attempts = failure.Attempts();
        const auto baseline = allocator.Stats().liveAllocations;
        CHECK(attempts != 0);
        for (uint64 index = 1; index <= attempts; ++index) {
            failure.FailOnAttempt(index);
            auto failed = SameWireValue(failure, wire, left.View(), wire, right.View());
            CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
            CHECK(allocator.Stats().liveAllocations == baseline);
        }

        // 중첩이 한도를 넘으면 견주지 않는다.
        Array<uint8> deepLeft =
            RecordOf(allocator, InnerId, ItemsId, WireType::PackedRecords, packed.View());
        Array<uint8> deepRight =
            RecordOf(allocator, InnerId, ItemsId, WireType::RecordList, tagged.View());
        for (uint32 depth = 0; depth <= MaxStructDepth; ++depth) {
            deepLeft = RecordOf(allocator, InnerId, ItemsId, WireType::Record, deepLeft.View());
            deepRight = RecordOf(allocator, InnerId, ItemsId, WireType::Record, deepRight.View());
        }

        const uint32 record = Tag(WireType::Record);
        CHECK(SameWireValue(allocator, record, deepLeft.View(), record, deepRight.View()).Error() ==
              ErrorCode::CapacityExceeded);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace packed_array_walk_tests_file
