#include <AssetRuntime/DuplicatedTextId.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/TypeSchema.h>
#include <Prefab/PrefabOverride.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <Serialization/TextWire.h>
#include <TestSupport/Test.h>

// override 집합 payload 안 에셋 문구 id 바꾸기 시험이다(Docs/Design/LevelPackage/
// 04-CookDuplicateReferences.ko.md 4.2절 LZ5c2a2, Docs/Design/Prefab 16.34.2절 D10): 값
// payload(Text wire, Record 안), Map 값, 추가 노드 record의 Localized id가
// DeriveDuplicatedTextId(사본, 옛)로 바뀌고(같은 옛 id는 같은 새 id) Invariant·key byte는
// 그대로인지, 오류를 본다.
using namespace rocks;
namespace prefab_override_text_ids_tests_file {

namespace {

// 시험 Record의 schema다(걷기는 schema를 보지 않는다).
constexpr Guid TextSchema{0x5054494eull, 1};
// 시험 Localized id의 high다(low가 번호).
constexpr uint64 TextHigh = 0x50544944ull;
// 시험 Localized 값의 sourceRevision이다.
constexpr uint64 TextRevision = 4;
// 사본 id다.
constexpr AssetId CopyAsset{Guid{0x50544943ull, 1}};

Guid OldId(uint64 low) noexcept {
    return Guid{TextHigh, low};
}

Guid FieldOf(uint64 index) noexcept {
    return Guid{0x50544646ull, index};
}

// Localized Text wire byte다.
Array<uint8> LocalizedBytes(Allocator& allocator, Guid id) noexcept {
    ArchiveWriter writer(allocator);
    TextWireValue value;
    value.form = TextWireForm::Localized;
    value.textId = id;
    value.sourceRevision = TextRevision;
    value.source = "Sign";
    CHECK(WriteTextWire(writer, value));
    Array<uint8> out(allocator);
    CHECK(out.TryAppend(writer.View()));
    return out;
}

// Invariant Text wire byte다.
Array<uint8> InvariantBytes(Allocator& allocator) noexcept {
    ArchiveWriter writer(allocator);
    TextWireValue value;
    value.form = TextWireForm::Invariant;
    value.source = "Fixed";
    CHECK(WriteTextWire(writer, value));
    Array<uint8> out(allocator);
    CHECK(out.TryAppend(writer.View()));
    return out;
}

// Text 필드 하나와 Bytes 필드 하나(opaque)인 Record다.
Array<uint8> TextRecordBytes(Allocator& allocator, Guid id) noexcept {
    const Array<uint8> text = LocalizedBytes(allocator, id);
    const uint8 opaque[] = {1, 2, 3};
    RecordBuilder record(allocator, TextSchema, 1);
    CHECK(record.AddField(FieldOf(1), WireType::Text, text.View()));
    CHECK(record.AddField(FieldOf(2), WireType::Bytes, Span<const uint8>(opaque, 3)));
    auto built = record.Build();
    CHECK(built);
    return built ? Move(built.Value()) : Array<uint8>(allocator);
}

void AddValue(PrefabOverrideSet& set, WireType wire, Array<uint8>&& payload) noexcept {
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = 1;
    value.wireType = static_cast<uint32>(wire);
    CHECK(value.path.TryPushBack(FieldOf(set.values.Size() + 1)));
    value.payload = Move(payload);
    CHECK(set.values.TryPushBack(Move(value)));
}

// Text wire byte의 Localized id다(Localized가 아니면 빈 Guid).
Guid IdIn(Span<const uint8> bytes) noexcept {
    auto reader = ArchiveReader::Create(bytes);
    if (!reader) {
        return Guid{};
    }

    auto read = ReadTextWire(reader.Value());
    return read && read.Value().form == TextWireForm::Localized ? read.Value().textId : Guid{};
}

// Record 첫 필드(Text)의 Localized id다.
Guid IdInRecord(Allocator& allocator, Span<const uint8> record) noexcept {
    auto reader = RecordReader::Open(allocator, record, TextSchema, 1, 1);
    if (!reader) {
        return Guid{};
    }

    auto field = reader.Value().Next();
    return field ? IdIn(field.Value().payload) : Guid{};
}

// 시험 집합이다: 값 Text 1, Record 안 Text 2, Invariant, Map 값 Text 1(값 0과 같은 옛 id), 추가
// record Text 3.
void Fill(Allocator& allocator, PrefabOverrideSet& set) noexcept {
    AddValue(set, WireType::Text, LocalizedBytes(allocator, OldId(1)));
    AddValue(set, WireType::Record, TextRecordBytes(allocator, OldId(2)));
    AddValue(set, WireType::Text, InvariantBytes(allocator));

    PrefabKeyOverride mapKey(allocator);
    mapKey.address = 1;
    mapKey.keyKind = static_cast<uint32>(ValueKind::Int32);
    const uint8 key[] = {7, 0, 0, 0, 0, 0, 0, 0};
    CHECK(mapKey.key.TryAppend(Span<const uint8>(key, sizeof(key))));
    mapKey.valueWireType = static_cast<uint32>(WireType::Text);
    mapKey.value = LocalizedBytes(allocator, OldId(1));
    CHECK(mapKey.path.TryPushBack(FieldOf(11)));
    CHECK(set.keys.TryPushBack(Move(mapKey)));

    PrefabAddedNode added(allocator);
    added.type = FieldOf(20);
    added.schemaVersion = 1;
    added.record = TextRecordBytes(allocator, OldId(3));
    CHECK(set.added.TryPushBack(Move(added)));
}

} // namespace

// 값 payload·Record 안·Map 값·추가 record의 Localized id가 사본 id에서 파생한 값이 되고(같은 옛
// id 1은 값과 Map 값에서 같은 새 id), Invariant와 key byte는 그대로다.
TEST(PrefabOverride_RewriteTextIds) {
    SystemAllocator allocator;
    {
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        const Array<uint8> invariantBefore = InvariantBytes(allocator);
        auto rewritten = RewritePrefabOverrideTextIds(allocator, set, CopyAsset);
        REQUIRE(rewritten);
        // 값 1, Record 안 2, Map 값 1, 추가 record 3.
        CHECK(rewritten.Value() == 4);

        const Guid new1 = DeriveDuplicatedTextId(CopyAsset, OldId(1));
        const Guid new2 = DeriveDuplicatedTextId(CopyAsset, OldId(2));
        const Guid new3 = DeriveDuplicatedTextId(CopyAsset, OldId(3));
        CHECK(new1 != OldId(1) && new1 != new2 && new2 != new3);
        REQUIRE(set.values.Size() == 3);
        CHECK(IdIn(set.values[0].payload.View()) == new1);
        CHECK(IdInRecord(allocator, set.values[1].payload.View()) == new2);
        REQUIRE(set.values[2].payload.Size() == invariantBefore.Size());
        bool sameInvariant = true;
        for (usize index = 0; index < invariantBefore.Size(); ++index) {
            sameInvariant = sameInvariant && set.values[2].payload[index] == invariantBefore[index];
        }

        CHECK(sameInvariant);
        REQUIRE(set.keys.Size() == 1);
        CHECK(set.keys[0].key[0] == 7);
        CHECK(IdIn(set.keys[0].value.View()) == new1);
        REQUIRE(set.added.Size() == 1);
        CHECK(IdInRecord(allocator, set.added[0].record.View()) == new3);

        // 원문·sourceRevision은 그대로다.
        auto reader = ArchiveReader::Create(set.values[0].payload.View());
        REQUIRE(reader);
        auto read = ReadTextWire(reader.Value());
        REQUIRE(read);
        CHECK(read.Value().sourceRevision == TextRevision);
        CHECK(read.Value().source == StringView("Sign"));

        // Text가 없는 집합은 0이다.
        PrefabOverrideSet empty(allocator);
        auto none = RewritePrefabOverrideTextIds(allocator, empty, CopyAsset);
        REQUIRE(none);
        CHECK(none.Value() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 오류: 사본 id null InvalidArgument(집합은 그대로), 손상 Text payload CorruptData.
TEST(PrefabOverride_RewriteTextIdsErrors) {
    SystemAllocator allocator;
    {
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        CHECK(RewritePrefabOverrideTextIds(allocator, set, AssetId{}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(IdIn(set.values[0].payload.View()) == OldId(1));

        PrefabOverrideSet broken(allocator);
        Array<uint8> cut = LocalizedBytes(allocator, OldId(1));
        REQUIRE(cut.TryResize(cut.Size() - 1));
        AddValue(broken, WireType::Text, Move(cut));
        CHECK(RewritePrefabOverrideTextIds(allocator, broken, CopyAsset).Error() ==
              ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace prefab_override_text_ids_tests_file
