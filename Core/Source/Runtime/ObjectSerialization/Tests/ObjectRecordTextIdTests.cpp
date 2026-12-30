#include <Base/Endian.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/PropertyBagTypes.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Archive.h>
#include <Serialization/PropertyBagWire.h>
#include <Serialization/Record.h>
#include <Serialization/TextWire.h>
#include <TestSupport/Test.h>

// 스키마 없는 에셋 문구 id 다시 쓰기 시험이다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2 — RewriteWireTextIds). 손으로 만든 wire로 Record
// 필드·Optional·Map 키와 값·Set 원소·ValueArray 원소·중첩 Record·Record 목록·InstancedStruct·
// PropertyBag 안의 Localized Text id를 제자리에서 바꾸는지, 비어 있음·Invariant·코드 문구는
// 그대로인지, 원문·sourceRevision·byte 수가 그대로인지, 오류를 본다.
using namespace rocks;
namespace object_record_text_id_tests_file {

namespace {

// 시험 Record의 schema다(걷기는 schema를 보지 않는다).
constexpr Guid TextSchema{0x7e47, 1};
// 시험 Localized id의 high 칸이다(low는 번호 — 바꾸기 콜백이 이 high만 바꾼다).
constexpr uint64 OldTextHigh = 0x7e47a;
// 바꾼 id의 high 칸이다.
constexpr uint64 NewTextHigh = 0x7e47b;
// 시험 Localized 값의 sourceRevision이다.
constexpr uint64 TextRevision = 9;
// Map 값 Text의 U32 키다.
constexpr uint32 MapKey = 3;
// Text 키 Map의 U32 값이다.
constexpr uint32 MapValue = 4;
// PropertyBag 서술 하나의 id다.
constexpr Guid BagPropertyId{0x7e4b, 1};
// 없는 Text 형태 byte다(TextWireForm은 0..3).
constexpr uint8 BadTextForm = 4;
// Localized 값의 원문 길이 칸 위치다(형태 1 + id 16 + sourceRevision 8).
constexpr usize SourceLengthOffset = 25;
// 시험 Localized id 수(0..TextCount-1)다.
constexpr uint64 TextCount = 10;

Guid OldId(uint64 index) noexcept {
    return Guid{OldTextHigh, index + 1};
}

Guid NewId(uint64 index) noexcept {
    return Guid{NewTextHigh, index + 1};
}

// 필드 ID다(오름차순).
Guid FieldOf(uint64 index) noexcept {
    return Guid{0xf1e1d, index};
}

uint32 Tag(WireType type) noexcept {
    return static_cast<uint32>(type);
}

bool AppendLocalized(ArchiveWriter& out, uint64 index) noexcept {
    TextWireValue value;
    value.form = TextWireForm::Localized;
    value.textId = OldId(index);
    value.sourceRevision = TextRevision;
    value.source = "Hello";
    return static_cast<bool>(WriteTextWire(out, value));
}

bool AppendInvariant(ArchiveWriter& out) noexcept {
    TextWireValue value;
    value.form = TextWireForm::Invariant;
    value.source = "Plain";
    return static_cast<bool>(WriteTextWire(out, value));
}

bool AppendCodeLiteral(ArchiveWriter& out) noexcept {
    TextWireValue value;
    value.form = TextWireForm::CodeLiteral;
    value.key = "Test.Key";
    value.source = "Code";
    return static_cast<bool>(WriteTextWire(out, value));
}

// Localized 값 하나를 담은 Record다(schema·버전 1).
Result<Array<uint8>> TextRecord(Allocator& allocator, uint64 index) noexcept {
    ArchiveWriter text(allocator);
    if (!AppendLocalized(text, index)) {
        return Result<Array<uint8>>::Failure(ErrorCode::OutOfMemory);
    }

    RecordBuilder record(allocator, TextSchema, 1);
    if (auto added = record.AddField(FieldOf(1), WireType::Text, text.View()); !added) {
        return Result<Array<uint8>>::Failure(added.Error());
    }

    return record.Build();
}

// 바꾸기 콜백이다: 시험 id(OldTextHigh)는 같은 번호의 NewId로, 나머지는 그대로다. 부른 수를 센다.
Guid ShiftTextIds(void* user, Guid id) noexcept {
    ++*static_cast<usize*>(user);
    return id.high == OldTextHigh ? Guid{NewTextHigh, id.low} : id;
}

// null id를 돌려주는 콜백이다(InvalidArgument 시험).
Guid NullTextId(void*, Guid) noexcept {
    return Guid{};
}

// 찾은 Localized id의 집계다(옛·새 번호별).
struct TextTally {
    usize oldById[TextCount]{};
    usize newById[TextCount]{};
    usize other = 0;
};

// 집계 콜백이다(같은 id를 돌려준다 — 바꾸지 않는 걷기).
Guid CountTextIds(void* user, Guid id) noexcept {
    TextTally& tally = *static_cast<TextTally*>(user);
    bool known = false;
    for (uint64 index = 0; index < TextCount; ++index) {
        if (id == OldId(index)) {
            ++tally.oldById[index];
            known = true;
        }

        if (id == NewId(index)) {
            ++tally.newById[index];
            known = true;
        }
    }

    tally.other += known ? 0 : 1;
    return id;
}

// 모든 자리를 담은 Record다: 0 필드 Localized, Optional 1, Map {3 → 2}, ValueArray {3, Invariant,
// 0}, 중첩 Record 4, Record 목록 [5], InstancedStruct 6, Map {7 → 4}(Text 키), Set {8},
// PropertyBag 9, Bytes(opaque), 비어 있음, Invariant, 코드 문구.
Result<Array<uint8>> AllPositions(Allocator& allocator) noexcept {
    using Out = Result<Array<uint8>>;
    RecordBuilder record(allocator, TextSchema, 1);
    uint64 field = 0;
    auto add = [&](WireType type, Span<const uint8> payload) noexcept {
        return record.AddField(FieldOf(++field), type, payload);
    };

    ArchiveWriter direct(allocator);
    ArchiveWriter optional(allocator);
    ArchiveWriter map(allocator);
    ArchiveWriter keyed(allocator);
    ArchiveWriter set(allocator);
    ArchiveWriter array(allocator);
    ArchiveWriter list(allocator);
    ArchiveWriter empty(allocator);
    ArchiveWriter invariant(allocator);
    ArchiveWriter code(allocator);
    auto nested = TextRecord(allocator, 4);
    auto listed = TextRecord(allocator, 5);
    auto instanced = TextRecord(allocator, 6);
    auto bagged = TextRecord(allocator, 9);
    if (!nested || !listed || !instanced || !bagged) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    TextWireValue emptyValue;
    const bool written =
        AppendLocalized(direct, 0) && optional.WriteBool(true) &&
        optional.WriteU32(Tag(WireType::Text)) && AppendLocalized(optional, 1) &&
        map.WriteU32(Tag(WireType::U32)) && map.WriteU32(Tag(WireType::Text)) && map.WriteU32(1) &&
        map.WriteU32(MapKey) && AppendLocalized(map, 2) && array.WriteU32(Tag(WireType::Text)) &&
        array.WriteU32(3) && AppendLocalized(array, 3) && AppendInvariant(array) &&
        AppendLocalized(array, 0) && list.WriteU32(1) && list.WriteU64(listed.Value().Size()) &&
        list.WriteRaw(listed.Value().View()) &&
        static_cast<bool>(WriteTextWire(empty, emptyValue)) && AppendInvariant(invariant) &&
        AppendCodeLiteral(code) && keyed.WriteU32(Tag(WireType::Text)) &&
        keyed.WriteU32(Tag(WireType::U32)) && keyed.WriteU32(1) && AppendLocalized(keyed, 7) &&
        keyed.WriteU32(MapValue) && set.WriteU32(Tag(WireType::Text)) && set.WriteU32(1) &&
        AppendLocalized(set, 8);
    if (!written) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    ArchiveWriter bag(allocator);
    auto bagWriter = PropertyBagWireWriter::Begin(bag, false, PropertyBagFormatVersion, 1);
    if (!bagWriter) {
        return Out::Failure(bagWriter.Error());
    }

    PropertyBagWireDesc desc;
    desc.id = BagPropertyId;
    desc.name = "Title";
    if (!bagWriter.Value().AddDesc(desc) || !bag.WriteRaw(bagged.Value().View()) ||
        !bagWriter.Value().End()) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const uint8 bytes[] = {1, 2, 3, 4};
    const bool added =
        add(WireType::Text, direct.View()) && add(WireType::Optional, optional.View()) &&
        add(WireType::Map, map.View()) && add(WireType::ValueArray, array.View()) &&
        add(WireType::Record, nested.Value().View()) && add(WireType::RecordList, list.View()) &&
        add(WireType::InstancedStruct, instanced.Value().View()) &&
        add(WireType::Map, keyed.View()) && add(WireType::Set, set.View()) &&
        add(WireType::PropertyBag, bag.View()) && add(WireType::Bytes, Span<const uint8>(bytes)) &&
        add(WireType::Text, empty.View()) && add(WireType::Text, invariant.View()) &&
        add(WireType::Text, code.View());
    if (!added) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    return record.Build();
}

// 두 byte 열이 같은지다.
bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// Localized 자리 수다: 필드 0, Optional 1, Map 2, ValueArray 3·0, 중첩 4, 목록 5,
// InstancedStruct 6, Map 키 7, Set 8, PropertyBag 9.
constexpr usize LocalizedSpots = 11;

// 읽기 걷기(ScanWireTexts)가 넘긴 값의 집계다.
struct ScanTally {
    usize localizedById[TextCount]{};
    usize codeLiterals = 0;
    // 시험 값과 다른 원문·sourceRevision·key, 넘기면 안 되는 형태(비어 있음·Invariant), 모르는
    // id다.
    usize wrong = 0;
    // 이 수만큼 넘긴 뒤에는 실패를 돌려준다(0이면 실패하지 않는다).
    usize failAfter = 0;
    usize calls = 0;
};

// 읽기 콜백이다(user는 ScanTally).
Result<void> TallyTexts(void* user, const TextWireValue& value) noexcept {
    ScanTally& tally = *static_cast<ScanTally*>(user);
    ++tally.calls;
    if (tally.failAfter != 0 && tally.calls > tally.failAfter) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (value.form == TextWireForm::CodeLiteral) {
        ++tally.codeLiterals;
        tally.wrong +=
            value.key == StringView("Test.Key") && value.source == StringView("Code") ? 0 : 1;
        return Result<void>::Success();
    }

    if (value.form != TextWireForm::Localized || value.sourceRevision != TextRevision ||
        value.source != StringView("Hello")) {
        ++tally.wrong;
        return Result<void>::Success();
    }

    for (uint64 index = 0; index < TextCount; ++index) {
        if (value.textId == OldId(index)) {
            ++tally.localizedById[index];
            return Result<void>::Success();
        }
    }

    ++tally.wrong;
    return Result<void>::Success();
}

} // namespace

// 모든 자리의 Localized id를 바꾸고(같은 옛 id 0 둘은 같은 새 id) 비어 있음·Invariant·코드 문구는
// 콜백에 넘기지 않는다. byte 수는 같고 바뀐 byte는 id high 칸 안뿐이다. Bytes는 opaque다. 다시
// 걸으면 옛 id가 없다. 바꿀 것이 없는 두 번째 다시 쓰기는 0이다.
TEST(ObjectRecord_RewriteWireTextIdsAllPositions) {
    SystemAllocator allocator;
    {
        auto record = AllPositions(allocator);
        REQUIRE(record);
        auto before = AllPositions(allocator);
        REQUIRE(before);

        TextTally original;
        auto counted = RewriteWireTextIds(allocator, Tag(WireType::Record), record.Value().View(),
                                          &CountTextIds, &original);
        REQUIRE(counted);
        CHECK(counted.Value().rewritten == 0);
        CHECK(counted.Value().opaque == 1);
        CHECK(original.oldById[0] == 2);
        for (uint64 index = 1; index < TextCount; ++index) {
            CHECK(original.oldById[index] == 1);
        }

        CHECK(original.other == 0);

        usize asked = 0;
        auto rewritten = RewriteWireTextIds(allocator, Tag(WireType::Record), record.Value().View(),
                                            &ShiftTextIds, &asked);
        REQUIRE(rewritten);
        CHECK(asked == LocalizedSpots);
        CHECK(rewritten.Value().rewritten == LocalizedSpots);
        CHECK(rewritten.Value().opaque == 1);
        REQUIRE(record.Value().Size() == before.Value().Size());
        usize differing = 0;
        for (usize index = 0; index < record.Value().Size(); ++index) {
            differing += record.Value()[index] != before.Value()[index] ? 1 : 0;
        }

        // high 칸은 0x7e47a → 0x7e47b라 자리마다 첫 byte 하나만 다르다.
        CHECK(differing == LocalizedSpots);

        TextTally after;
        auto again = RewriteWireTextIds(allocator, Tag(WireType::Record), record.Value().View(),
                                        &CountTextIds, &after);
        REQUIRE(again);
        CHECK(after.newById[0] == 2);
        for (uint64 index = 0; index < TextCount; ++index) {
            CHECK(after.oldById[index] == 0);
        }

        CHECK(after.other == 0);

        asked = 0;
        auto unchanged = RewriteWireTextIds(allocator, Tag(WireType::Record), record.Value().View(),
                                            &ShiftTextIds, &asked);
        REQUIRE(unchanged);
        CHECK(asked == LocalizedSpots);
        CHECK(unchanged.Value().rewritten == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 단위 값 입구: Localized 하나는 id만 바뀌고 원문·sourceRevision은 그대로다. 비어 있음·Invariant·
// 코드 문구 단위는 콜백을 부르지 않는다.
TEST(ObjectRecord_RewriteWireTextIdsUnit) {
    SystemAllocator allocator;
    {
        ArchiveWriter single(allocator);
        REQUIRE(AppendLocalized(single, 2));
        Array<uint8> unit(allocator);
        REQUIRE(unit.TryAppend(single.View()));
        usize asked = 0;
        auto one =
            RewriteWireTextIds(allocator, Tag(WireType::Text), unit.View(), &ShiftTextIds, &asked);
        REQUIRE(one);
        CHECK(one.Value().rewritten == 1);
        auto reader = ArchiveReader::Create(unit.View());
        REQUIRE(reader);
        auto read = ReadTextWire(reader.Value());
        REQUIRE(read);
        CHECK(read.Value().form == TextWireForm::Localized);
        CHECK(read.Value().textId == NewId(2));
        CHECK(read.Value().sourceRevision == TextRevision);
        CHECK(read.Value().source == StringView("Hello"));

        ArchiveWriter others(allocator);
        TextWireValue emptyValue;
        REQUIRE(WriteTextWire(others, emptyValue));
        ArchiveWriter invariant(allocator);
        REQUIRE(AppendInvariant(invariant));
        ArchiveWriter code(allocator);
        REQUIRE(AppendCodeLiteral(code));
        ArchiveWriter* writers[] = {&others, &invariant, &code};
        for (ArchiveWriter* writer : writers) {
            Array<uint8> bytes(allocator);
            REQUIRE(bytes.TryAppend(writer->View()));
            asked = 0;
            auto kept = RewriteWireTextIds(allocator, Tag(WireType::Text), bytes.View(),
                                           &ShiftTextIds, &asked);
            REQUIRE(kept);
            CHECK(kept.Value().rewritten == 0);
            CHECK(asked == 0);
            CHECK(SameBytes(bytes.View(), writer->View()));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 오류: remap null InvalidArgument, remap이 null id InvalidArgument, 남는 byte·잘린 Text·잘린
// Record CorruptData.
TEST(ObjectRecord_RewriteWireTextIdsErrors) {
    SystemAllocator allocator;
    {
        ArchiveWriter single(allocator);
        REQUIRE(AppendLocalized(single, 0));
        Array<uint8> unit(allocator);
        REQUIRE(unit.TryAppend(single.View()));
        usize asked = 0;
        CHECK(RewriteWireTextIds(allocator, Tag(WireType::Text), unit.View(), nullptr, nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(RewriteWireTextIds(allocator, Tag(WireType::Text), unit.View(), &NullTextId, nullptr)
                  .Error() == ErrorCode::InvalidArgument);

        Array<uint8> longer(allocator);
        REQUIRE(longer.TryAppend(single.View()));
        REQUIRE(longer.TryPushBack(0));
        CHECK(
            RewriteWireTextIds(allocator, Tag(WireType::Text), longer.View(), &ShiftTextIds, &asked)
                .Error() == ErrorCode::CorruptData);

        // 없는 형태 byte와 자리를 넘는 원문 길이도 손상이다.
        Array<uint8> badForm(allocator);
        REQUIRE(badForm.TryAppend(single.View()));
        badForm[0] = BadTextForm;
        CHECK(RewriteWireTextIds(allocator, Tag(WireType::Text), badForm.View(), &ShiftTextIds,
                                 &asked)
                  .Error() == ErrorCode::CorruptData);
        Array<uint8> overlong(allocator);
        REQUIRE(overlong.TryAppend(single.View()));
        overlong[SourceLengthOffset + 1] = 0xff;
        CHECK(RewriteWireTextIds(allocator, Tag(WireType::Text), overlong.View(), &ShiftTextIds,
                                 &asked)
                  .Error() == ErrorCode::CorruptData);

        REQUIRE(unit.TryResize(unit.Size() - 1));
        CHECK(RewriteWireTextIds(allocator, Tag(WireType::Text), unit.View(), &ShiftTextIds, &asked)
                  .Error() == ErrorCode::CorruptData);

        auto record = AllPositions(allocator);
        REQUIRE(record);
        constexpr usize CutBytes = 3;
        CHECK(
            RewriteWireTextIds(allocator, Tag(WireType::Record),
                               Span<uint8>(record.Value().Data(), record.Value().Size() - CutBytes),
                               &ShiftTextIds, &asked)
                .Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 읽기 걷기(LZ5c3d2a): 모든 자리의 Localized를 한 번씩(같은 옛 id 0 둘), 코드 문구를 하나 넘기고
// 비어 있음·Invariant는 넘기지 않는다. Bytes는 opaque 1이다. payload byte는 그대로다. 단위 값
// 입구도 같다.
TEST(ObjectRecord_ScanWireTextsAllPositions) {
    SystemAllocator allocator;
    {
        auto record = AllPositions(allocator);
        REQUIRE(record);
        auto before = AllPositions(allocator);
        REQUIRE(before);

        ScanTally tally;
        auto scanned = ScanWireTexts(allocator, Tag(WireType::Record), record.Value().View(),
                                     &TallyTexts, &tally);
        REQUIRE(scanned);
        CHECK(scanned.Value().visited == LocalizedSpots + 1);
        CHECK(scanned.Value().opaque == 1);
        CHECK(tally.calls == LocalizedSpots + 1);
        CHECK(tally.localizedById[0] == 2);
        for (uint64 index = 1; index < TextCount; ++index) {
            CHECK(tally.localizedById[index] == 1);
        }

        CHECK(tally.codeLiterals == 1);
        CHECK(tally.wrong == 0);
        CHECK(SameBytes(record.Value().View(), before.Value().View()));

        ArchiveWriter single(allocator);
        REQUIRE(AppendLocalized(single, 2));
        ScanTally unit;
        auto one = ScanWireTexts(allocator, Tag(WireType::Text), single.View(), &TallyTexts, &unit);
        REQUIRE(one);
        CHECK(one.Value().visited == 1);
        CHECK(one.Value().opaque == 0);
        CHECK(unit.localizedById[2] == 1);

        ArchiveWriter code(allocator);
        REQUIRE(AppendCodeLiteral(code));
        ScanTally coded;
        auto literal =
            ScanWireTexts(allocator, Tag(WireType::Text), code.View(), &TallyTexts, &coded);
        REQUIRE(literal);
        CHECK(literal.Value().visited == 1);
        CHECK(coded.codeLiterals == 1);
        CHECK(coded.wrong == 0);

        ArchiveWriter others(allocator);
        TextWireValue emptyValue;
        REQUIRE(WriteTextWire(others, emptyValue));
        ArchiveWriter invariant(allocator);
        REQUIRE(AppendInvariant(invariant));
        ArchiveWriter* writers[] = {&others, &invariant};
        for (ArchiveWriter* writer : writers) {
            ScanTally skipped;
            auto kept = ScanWireTexts(allocator, Tag(WireType::Text), writer->View(), &TallyTexts,
                                      &skipped);
            REQUIRE(kept);
            CHECK(kept.Value().visited == 0);
            CHECK(skipped.calls == 0);
        }

        const uint8 bytes[] = {1, 2, 3};
        ScanTally opaque;
        auto blind = ScanWireTexts(allocator, Tag(WireType::Bytes), Span<const uint8>(bytes),
                                   &TallyTexts, &opaque);
        REQUIRE(blind);
        CHECK(blind.Value().visited == 0);
        CHECK(blind.Value().opaque == 1);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 읽기 걷기 오류: visit null InvalidArgument, visit 실패는 그 오류로 멈춤(그 뒤는 부르지 않는다),
// 없는 형태 byte·남는 byte·잘린 Record CorruptData.
TEST(ObjectRecord_ScanWireTextsErrors) {
    SystemAllocator allocator;
    {
        auto record = AllPositions(allocator);
        REQUIRE(record);
        CHECK(
            ScanWireTexts(allocator, Tag(WireType::Record), record.Value().View(), nullptr, nullptr)
                .Error() == ErrorCode::InvalidArgument);

        constexpr usize FailAfter = 3;
        ScanTally failing;
        failing.failAfter = FailAfter;
        CHECK(ScanWireTexts(allocator, Tag(WireType::Record), record.Value().View(), &TallyTexts,
                            &failing)
                  .Error() == ErrorCode::Unsupported);
        CHECK(failing.calls == FailAfter + 1);

        ArchiveWriter single(allocator);
        REQUIRE(AppendLocalized(single, 0));
        Array<uint8> badForm(allocator);
        REQUIRE(badForm.TryAppend(single.View()));
        badForm[0] = BadTextForm;
        ScanTally tally;
        CHECK(ScanWireTexts(allocator, Tag(WireType::Text), badForm.View(), &TallyTexts, &tally)
                  .Error() == ErrorCode::CorruptData);
        Array<uint8> longer(allocator);
        REQUIRE(longer.TryAppend(single.View()));
        REQUIRE(longer.TryPushBack(0));
        CHECK(ScanWireTexts(allocator, Tag(WireType::Text), longer.View(), &TallyTexts, &tally)
                  .Error() == ErrorCode::CorruptData);
        // 손상 값은 넘기기 전에 거른다.
        CHECK(tally.calls == 0);

        constexpr usize CutBytes = 3;
        CHECK(ScanWireTexts(
                  allocator, Tag(WireType::Record),
                  Span<const uint8>(record.Value().Data(), record.Value().Size() - CutBytes),
                  &TallyTexts, &tally)
                  .Error() == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_record_text_id_tests_file
