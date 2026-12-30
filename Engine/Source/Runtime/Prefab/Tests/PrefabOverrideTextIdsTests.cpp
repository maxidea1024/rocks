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

// 읽기 걷기가 넘긴 자리 하나다.
struct SeenText {
    PrefabOverrideTextSite site{};
    TextWireForm form = TextWireForm::Empty;
    Guid id;
    // 시험 값과 같은 원문·sourceRevision(Localized)·키(코드 문구)인지다.
    bool expected = false;
};

// 시험 코드 문구 값의 키다.
constexpr StringView CodeKey = "Prefab.Sign";
// 시험 코드 문구 값의 원문이다.
constexpr StringView CodeSource = "Code";

// 읽기 걷기 집계다(SeenCapacity를 넘으면 overflow를 센다).
constexpr usize SeenCapacity = 8;

struct SeenTexts {
    SeenText items[SeenCapacity]{};
    usize count = 0;
    usize overflow = 0;
    // 콜백을 부른 수다(실패한 부름 포함).
    usize calls = 0;
    // 이 수만큼 넘긴 뒤에는 실패를 돌려준다(0이면 실패하지 않는다).
    usize failAfter = 0;
};

Result<void> RecordSeen(void* user, const PrefabOverrideTextSite& site,
                        const TextWireValue& value) noexcept {
    SeenTexts& seen = *static_cast<SeenTexts*>(user);
    ++seen.calls;
    if (seen.failAfter != 0 && seen.count >= seen.failAfter) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (seen.count == SeenCapacity) {
        ++seen.overflow;
        return Result<void>::Success();
    }

    SeenText& item = seen.items[seen.count];
    item.site = site;
    item.form = value.form;
    item.id = value.textId;
    if (value.form == TextWireForm::CodeLiteral) {
        item.expected = value.key == CodeKey && value.source == CodeSource;
    } else {
        item.expected = value.sourceRevision == TextRevision && value.source == StringView("Sign");
    }

    ++seen.count;
    return Result<void>::Success();
}

bool SeenAt(const SeenTexts& seen, usize at, PrefabOverrideTextSite::Kind kind, usize index,
            Guid id) noexcept {
    return at < seen.count && seen.items[at].site.kind == kind &&
           seen.items[at].site.index == index && seen.items[at].form == TextWireForm::Localized &&
           seen.items[at].id == id && seen.items[at].expected;
}

// 코드 문구 Text wire byte다.
Array<uint8> CodeLiteralBytes(Allocator& allocator) noexcept {
    ArchiveWriter writer(allocator);
    TextWireValue value;
    value.form = TextWireForm::CodeLiteral;
    value.key = CodeKey;
    value.source = CodeSource;
    CHECK(WriteTextWire(writer, value));
    Array<uint8> out(allocator);
    CHECK(out.TryAppend(writer.View()));
    return out;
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
        auto rewritten = RewritePrefabOverrideTextIds(allocator, set, CopyAsset, {});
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
        auto none = RewritePrefabOverrideTextIds(allocator, empty, CopyAsset, {});
        REQUIRE(none);
        CHECK(none.Value() == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 고른 id 목록(Localization 7.3절 LZ5c3e2b1 — 제자리 재발급): 목록의 id만 바꾸고(값과 Map 값의 옛
// id 1, 추가 record의 3) 안 든 id 2는 그대로다. 수는 바꾼 값만 센다. 목록 꼴이 아니면
// InvalidArgument이고 집합은 그대로다.
TEST(PrefabOverride_RewriteChosenTextIds) {
    SystemAllocator allocator;
    {
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        const Guid chosen[] = {OldId(1), OldId(3)};
        auto rewritten =
            RewritePrefabOverrideTextIds(allocator, set, CopyAsset, Span<const Guid>(chosen));
        REQUIRE(rewritten);
        CHECK(rewritten.Value() == 3);
        REQUIRE(set.values.Size() == 3);
        CHECK(IdIn(set.values[0].payload.View()) == DeriveDuplicatedTextId(CopyAsset, OldId(1)));
        CHECK(IdInRecord(allocator, set.values[1].payload.View()) == OldId(2));
        REQUIRE(set.keys.Size() == 1);
        CHECK(IdIn(set.keys[0].value.View()) == DeriveDuplicatedTextId(CopyAsset, OldId(1)));
        REQUIRE(set.added.Size() == 1);
        CHECK(IdInRecord(allocator, set.added[0].record.View()) ==
              DeriveDuplicatedTextId(CopyAsset, OldId(3)));

        PrefabOverrideSet untouched(allocator);
        Fill(allocator, untouched);
        const Guid unsorted[] = {OldId(3), OldId(1)};
        CHECK(RewritePrefabOverrideTextIds(allocator, untouched, CopyAsset,
                                           Span<const Guid>(unsorted))
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(IdIn(untouched.values[0].payload.View()) == OldId(1));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 오류: 사본 id null InvalidArgument(집합은 그대로), 손상 Text payload CorruptData.
TEST(PrefabOverride_RewriteTextIdsErrors) {
    SystemAllocator allocator;
    {
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        CHECK(RewritePrefabOverrideTextIds(allocator, set, AssetId{}, {}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(IdIn(set.values[0].payload.View()) == OldId(1));

        PrefabOverrideSet broken(allocator);
        Array<uint8> cut = LocalizedBytes(allocator, OldId(1));
        REQUIRE(cut.TryResize(cut.Size() - 1));
        AddValue(broken, WireType::Text, Move(cut));
        CHECK(RewritePrefabOverrideTextIds(allocator, broken, CopyAsset, {}).Error() ==
              ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 읽기 걷기(LZ5c3d2a): values → keys → added 차례로 Localized를 자리(목록·차례)와 함께 넘긴다.
// Invariant는 넘기지 않고, 값 없는 key·빈 추가 record는 건너뛴다. Record 안 Bytes는 opaque다. 집합
// byte는 그대로다.
TEST(PrefabOverride_ScanTexts) {
    SystemAllocator allocator;
    {
        using Kind = PrefabOverrideTextSite::Kind;
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        PrefabKeyOverride setKey(allocator);
        setKey.address = 1;
        setKey.keyKind = static_cast<uint32>(ValueKind::Int32);
        const uint8 key[] = {9, 0, 0, 0, 0, 0, 0, 0};
        CHECK(setKey.key.TryAppend(Span<const uint8>(key, sizeof(key))));
        CHECK(setKey.path.TryPushBack(FieldOf(12)));
        CHECK(set.keys.TryPushBack(Move(setKey)));
        PrefabAddedNode emptyAdded(allocator);
        emptyAdded.type = FieldOf(21);
        emptyAdded.schemaVersion = 1;
        CHECK(set.added.TryPushBack(Move(emptyAdded)));
        // 빈 record 뒤 추가 노드도 차례(index 2)로 가리킨다.
        PrefabAddedNode lastAdded(allocator);
        lastAdded.type = FieldOf(22);
        lastAdded.schemaVersion = 1;
        lastAdded.record = TextRecordBytes(allocator, OldId(4));
        CHECK(set.added.TryPushBack(Move(lastAdded)));
        // 코드 문구 값(values[3])도 넘긴다.
        AddValue(set, WireType::Text, CodeLiteralBytes(allocator));
        const Array<uint8> firstBefore = LocalizedBytes(allocator, OldId(1));

        SeenTexts seen;
        auto scanned = ScanPrefabOverrideTexts(allocator, set, &RecordSeen, &seen);
        REQUIRE(scanned);
        constexpr usize Visits = 6;
        CHECK(scanned.Value().visited == Visits);
        // Record 안 Bytes 셋(값 1, 추가 0·2).
        CHECK(scanned.Value().opaque == 3);
        REQUIRE(seen.count == Visits);
        CHECK(seen.overflow == 0);
        CHECK(SeenAt(seen, 0, Kind::Value, 0, OldId(1)));
        CHECK(SeenAt(seen, 1, Kind::Value, 1, OldId(2)));
        CHECK(seen.items[2].site.kind == Kind::Value);
        CHECK(seen.items[2].site.index == 3);
        CHECK(seen.items[2].form == TextWireForm::CodeLiteral);
        CHECK(seen.items[2].expected);
        CHECK(SeenAt(seen, 3, Kind::Key, 0, OldId(1)));
        CHECK(SeenAt(seen, 4, Kind::Added, 0, OldId(3)));
        CHECK(SeenAt(seen, 5, Kind::Added, 2, OldId(4)));

        REQUIRE(set.values[0].payload.Size() == firstBefore.Size());
        bool same = true;
        for (usize index = 0; index < firstBefore.Size(); ++index) {
            same = same && set.values[0].payload[index] == firstBefore[index];
        }

        CHECK(same);

        PrefabOverrideSet empty(allocator);
        SeenTexts none;
        auto nothing = ScanPrefabOverrideTexts(allocator, empty, &RecordSeen, &none);
        REQUIRE(nothing);
        CHECK(nothing.Value().visited == 0);
        CHECK(nothing.Value().opaque == 0);
        CHECK(none.count == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 읽기 걷기 오류: visit null InvalidArgument, visit 실패는 그 오류로 멈춤, 손상 Text payload
// CorruptData.
TEST(PrefabOverride_ScanTextsErrors) {
    SystemAllocator allocator;
    {
        PrefabOverrideSet set(allocator);
        Fill(allocator, set);
        CHECK(ScanPrefabOverrideTexts(allocator, set, nullptr, nullptr).Error() ==
              ErrorCode::InvalidArgument);

        SeenTexts failing;
        failing.failAfter = 2;
        CHECK(ScanPrefabOverrideTexts(allocator, set, &RecordSeen, &failing).Error() ==
              ErrorCode::Unsupported);
        // 세 번째(keys[0])에서 실패하고 added는 걷지 않는다.
        CHECK(failing.count == 2);
        CHECK(failing.calls == 3);

        PrefabOverrideSet broken(allocator);
        Array<uint8> cut = LocalizedBytes(allocator, OldId(1));
        REQUIRE(cut.TryResize(cut.Size() - 1));
        AddValue(broken, WireType::Text, Move(cut));
        SeenTexts seen;
        CHECK(ScanPrefabOverrideTexts(allocator, broken, &RecordSeen, &seen).Error() ==
              ErrorCode::CorruptData);
        CHECK(seen.count == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace prefab_override_text_ids_tests_file
