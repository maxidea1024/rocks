#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/CultureTag.h>
#include <Localization/Loc.h>
#include <Localization/LocalizationLog.h>
#include <Localization/Text.h>
#include <Localization/TextAllocatorOverride.h>
#include <Platform/Fatal.h>
#include "TextContextTestSupport.h"

using namespace rocks;
namespace catalog_binary_tests_file {
namespace {

// 머리 필드의 byte 위치다(7.6절 "LZ5b1a 구현 규칙").
constexpr usize VersionAt = 4;
constexpr usize FlagsAt = 8;
constexpr usize CountAt = 12;
constexpr usize HashAt = 32;

struct RawSlot {
    uint64 revision = 0;
    uint32 offset = 0;
    uint32 length = 0;
};

struct RawKeySlot {
    uint32 offset = 0;
    uint32 length = 0;
};

// 손으로 만드는 판 1 파일이다. 항목 수는 ids 크기, 묶음 길이는 각 묶음 크기다. 키 칸은
// HasCodeKeys일 때만 쓰고 키 묶음은 언제나 쓴다(표지 없이 키 묶음만 있는 파일을 만들려고).
struct RawCatalog {
    StringView magic = "RTXC";
    uint32 version = CatalogBinaryVersion;
    uint32 flags = 0;
    uint32 reserved = 0;
    StringView culture = "fr";
    Span<const TextId> ids;
    Span<const RawSlot> slots;
    Span<const RawKeySlot> keySlots;
    StringView translations;
    StringView keys;
};

Span<const uint8> BytesOf(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 내용 해시를 다시 쓴다(머리의 해시 앞 byte + 머리 뒤 모든 byte — 7.6절).
void Rehash(Array<uint8>& bytes) noexcept {
    Blake3Hasher hasher;
    hasher.Update(bytes.View().Left(HashAt));
    hasher.Update(bytes.View().Mid(CatalogBinaryHeaderBytes));
    const ContentHash hash = hasher.Finish();
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        bytes[HashAt + index] = hash.bytes[index];
    }
}

Array<uint8> Build(const RawCatalog& raw, Allocator& allocator) noexcept {
    Array<uint8> bytes(allocator);
    ByteWriter writer(bytes);
    writer.WriteBytes(BytesOf(raw.magic));
    writer.WriteU32LE(raw.version);
    writer.WriteU32LE(raw.flags);
    writer.WriteU32LE(static_cast<uint32>(raw.ids.Size()));
    writer.WriteU32LE(static_cast<uint32>(raw.culture.ByteCount()));
    writer.WriteU32LE(static_cast<uint32>(raw.translations.ByteCount()));
    writer.WriteU32LE(static_cast<uint32>(raw.keys.ByteCount()));
    writer.WriteU32LE(raw.reserved);
    const uint8 zeros[ContentHash::Bytes] = {};
    writer.WriteBytes(Span<const uint8>(zeros));
    writer.WriteBytes(BytesOf(raw.culture));
    for (const TextId& id : raw.ids) {
        writer.WriteU64LE(id.high);
        writer.WriteU64LE(id.low);
    }

    for (const RawSlot& slot : raw.slots) {
        writer.WriteU64LE(slot.revision);
        writer.WriteU32LE(slot.offset);
        writer.WriteU32LE(slot.length);
    }

    if ((raw.flags & CatalogBinaryHasCodeKeys) != 0) {
        for (const RawKeySlot& slot : raw.keySlots) {
            writer.WriteU32LE(slot.offset);
            writer.WriteU32LE(slot.length);
        }
    }

    writer.WriteBytes(BytesOf(raw.translations));
    writer.WriteBytes(BytesOf(raw.keys));
    if (writer.Failed() || bytes.Size() < CatalogBinaryHeaderBytes) {
        platform::Fatal("The test catalog bytes could not be built");
    }

    Rehash(bytes);
    return bytes;
}

ErrorCode ReadError(Span<const uint8> bytes, CatalogLimits limits = {}) noexcept {
    auto read = CatalogSnapshot::FromBinary(bytes, 1, limits);
    return read ? ErrorCode::None : read.Error();
}

// 두 항목(번역 "ab"·"c")의 올바른 파일 조각이다. 시험마다 한 곳만 바꾼다.
constexpr TextId GoodIds[] = {{1, 1}, {1, 2}};
constexpr RawSlot GoodSlots[] = {{1, 0, 2}, {1, 2, 1}};

RawCatalog GoodRaw() noexcept {
    RawCatalog raw;
    raw.ids = Span<const TextId>(GoodIds);
    raw.slots = Span<const RawSlot>(GoodSlots);
    raw.translations = "abc";
    return raw;
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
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

// 코드 문구가 아닌 항목의 id다. 0이 아닌 가장 작은 id라 키에서 나온 코드 문구 id보다 언제나 앞이다.
constexpr TextId PlainId = {0, 1};
constexpr StringView OkKey = "CatalogTest.Ok";

// 원문 언어 catalog 조각이다(7.6절 "LZ5b1b 구현 규칙"): 코드 문구가 아닌 항목 PlainId("c")와 코드
// 문구 하나(id는 키에서, 번역은 원문, revision은 원문에서). raw의 Span이 이 객체의 배열을
// 가리키므로 복사하지 않는다.
struct CodeRaw {
    CodeRaw() noexcept = default;
    CodeRaw(const CodeRaw&) = delete;
    CodeRaw& operator=(const CodeRaw&) = delete;
    TextId ids[2] = {};
    RawSlot slots[2] = {};
    RawKeySlot keySlots[2] = {};
    RawCatalog raw;
};

// translations는 "c" 뒤에 코드 문구 원문을 이은 것이다.
void FillCodeRaw(CodeRaw& code, StringView key, StringView translations) noexcept {
    const StringView source = translations.SliceBytes(1, translations.ByteCount() - 1);
    code.ids[0] = PlainId;
    code.ids[1] = CodeKeyTextId(key);
    if (!GuidLess(code.ids[0], code.ids[1])) {
        platform::Fatal("The test code text id sorts before the plain entry");
    }

    code.slots[0] = {1, 0, 1};
    code.slots[1] = {CodeTextSourceRevision(source), 1, static_cast<uint32>(source.ByteCount())};
    code.keySlots[0] = {0, 0};
    code.keySlots[1] = {0, static_cast<uint32>(key.ByteCount())};
    code.raw.flags = CatalogBinaryHasCodeKeys;
    code.raw.culture = "en";
    code.raw.ids = Span<const TextId>(code.ids);
    code.raw.slots = Span<const RawSlot>(code.slots);
    code.raw.keySlots = Span<const RawKeySlot>(code.keySlots);
    code.raw.translations = translations;
    code.raw.keys = key;
}

ErrorCode FillError(Span<const uint8> bytes, CatalogLimits limits = {},
                    StringView sourceCulture = "en") noexcept {
    auto filled = SetCodeTextRegistryFromCatalog(bytes, sourceCulture, limits);
    return filled ? ErrorCode::None : filled.Error();
}

// FromBinary와 등록부 채우기가 둘 다 CorruptData이고 등록부(항목 하나)가 그대로다.
bool BothCorrupt(Span<const uint8> bytes) noexcept {
    return ReadError(bytes) == ErrorCode::CorruptData &&
           FillError(bytes) == ErrorCode::CorruptData && CodeTextRegistrySize() == 1;
}

// text가 key의 코드 문구(CodeLiteral)이고 원문이 source다.
bool IsCodeLiteralOf(const Text& text, StringView key, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.form == TextPersistentForm::CodeLiteral &&
           view.key == key && view.source == source && view.id == CodeKeyTextId(key) &&
           view.sourceRevision == CodeTextSourceRevision(source);
}

// 시험이 등록부를 바꾸면 끝에 비운다(다른 시험이 빈 등록부를 본다).
struct CatalogRegistryScope {
    ~CatalogRegistryScope() noexcept {
        ClearCodeTextRegistry();
    }
};

// Localization 범주의 Warning·Error 수를 센다.
class CatalogLevelCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.category == LogLocalization.Name()) {
            warnings += event.level == LogLevel::Warning ? 1 : 0;
            errors += event.level == LogLevel::Error ? 1 : 0;
        }

        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 warnings = 0;
    uint32 errors = 0;
};

} // namespace

TEST(CatalogBinaryRoundTripMatchesCreate) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const char embedded[] = {'n', '\0', 'l'};
        const CatalogEntry entries[] = {{{2, 1}, 4, "deux-un"},
                                        {{1, 2}, 1, "Bonjour"},
                                        {{NumericLimits<uint64>::Max(), 0}, 9, "max"},
                                        {{0, 1}, 1, StringView(embedded, 3)},
                                        {{1, 1}, 3, "\xC3\xA9t\xC3\xA9"}};
        auto made = CatalogSnapshot::Create("fr-CA", 7, Span<const CatalogEntry>(entries));
        REQUIRE(made);
        Array<uint8> bytes(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), bytes));
        REQUIRE(bytes.Size() > CatalogBinaryHeaderBytes);
        CHECK(bytes[0] == 'R' && bytes[1] == 'T' && bytes[2] == 'X' && bytes[3] == 'C');
        CHECK(bytes[VersionAt] == CatalogBinaryVersion);
        CHECK(bytes[CountAt] == 5);

        auto read = CatalogSnapshot::FromBinary(bytes.View(), 11);
        REQUIRE(read);
        CHECK(read.Value().Culture() == StringView("fr-CA"));
        CHECK(read.Value().Revision() == 11);
        CHECK(read.Value().EntryCount() == 5);

        // 읽은 snapshot은 Create로 만든 것과 해석 결과(번역·stale·missing)가 같다.
        const TextContextSnapshot written = test::localization::ContextOf(made.Value());
        const TextContextSnapshot loaded = test::localization::ContextOf(read.Value());
        for (const CatalogEntry& entry : entries) {
            auto current = Text::Localized(entry.id, entry.sourceRevision, "source");
            auto stale = Text::Localized(entry.id, entry.sourceRevision + 1, "newer");
            REQUIRE(current && stale);
            auto shown = ResolveText(current.Value(), loaded);
            auto expected = ResolveText(current.Value(), written);
            auto old = ResolveText(stale.Value(), loaded);
            REQUIRE(shown && expected && old);
            CHECK(shown.Value().value.View() == expected.Value().value.View());
            CHECK(old.Value().value.View() == StringView("newer"));
            CHECK(old.Value().diagnostics.staleTranslations == 1);
        }

        auto absent = Text::Localized({5, 5}, 1, "absent");
        REQUIRE(absent);
        auto missing = ResolveText(absent.Value(), loaded);
        REQUIRE(missing);
        CHECK(missing.Value().value.View() == StringView("absent"));
        CHECK(missing.Value().diagnostics.missingTranslations == 1);

        // 쓰기는 결정적이다(같은 snapshot 두 번, 읽은 snapshot 다시 쓰기 모두 같은 byte).
        Array<uint8> again(allocator);
        Array<uint8> reread(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), again));
        REQUIRE(WriteCatalogBinary(read.Value(), reread));
        REQUIRE(again.Size() == bytes.Size() && reread.Size() == bytes.Size());
        for (usize index = 0; index < bytes.Size(); ++index) {
            CHECK(again[index] == bytes[index]);
            CHECK(reread[index] == bytes[index]);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryEmptyAndMaximumCatalogsRoundTrip) {
    constexpr uint64 Scramble = 0x9E3779B97F4A7C15ull;
    constexpr usize Target = 4321;
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        auto empty = CatalogSnapshot::Create("de", 1, Span<const CatalogEntry>());
        REQUIRE(empty);
        Array<uint8> emptyBytes(allocator);
        REQUIRE(WriteCatalogBinary(empty.Value(), emptyBytes));
        CHECK(emptyBytes.Size() == CatalogBinaryHeaderBytes + 2);
        auto emptyRead = CatalogSnapshot::FromBinary(emptyBytes.View(), 2);
        REQUIRE(emptyRead);
        CHECK(emptyRead.Value().EntryCount() == 0);
        CHECK(emptyRead.Value().Culture() == StringView("de"));

        Array<CatalogEntry> entries(allocator);
        REQUIRE(entries.TryReserve(MaxCatalogEntries));
        for (usize index = 1; index <= MaxCatalogEntries; ++index) {
            const StringView translation = index == Target ? StringView("y") : StringView("x");
            REQUIRE(entries.TryPushBack({{index * Scramble, index}, index, translation}));
        }

        auto many = CatalogSnapshot::Create("en", 1, entries.View());
        REQUIRE(many);
        Array<uint8> bytes(allocator);
        REQUIRE(WriteCatalogBinary(many.Value(), bytes));
        auto read = CatalogSnapshot::FromBinary(bytes.View(), 3);
        REQUIRE(read);
        CHECK(read.Value().EntryCount() == MaxCatalogEntries);
        auto text = Text::Localized({Target * Scramble, Target}, Target, "s");
        REQUIRE(text);
        auto shown = ResolveText(text.Value(), test::localization::ContextOf(read.Value()));
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == StringView("y"));

        // 한도: 항목 수·byte(번역 + culture)가 한도와 같으면 읽고 하나 넘으면 CapacityExceeded,
        // 한도 자체가 상한을 넘거나 revision 0이면 InvalidArgument다.
        CatalogLimits limits;
        limits.maxEntries = MaxCatalogEntries - 1;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::CapacityExceeded);
        limits.maxEntries = MaxCatalogEntries;
        limits.maxTotalBytes = MaxCatalogEntries + 2;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::None);
        limits.maxTotalBytes = MaxCatalogEntries + 1;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::CapacityExceeded);
        limits.maxTotalBytes = MaxCatalogBytes + 1;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::InvalidArgument);
        limits.maxTotalBytes = MaxCatalogBytes;
        limits.maxEntries = MaxCatalogEntries + 1;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::InvalidArgument);
        auto noRevision = CatalogSnapshot::FromBinary(bytes.View(), 0);
        CHECK(!noRevision && noRevision.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryWriteRejectsUnacceptedEmptyAndInvalidSnapshots) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Array<uint8> out(allocator);
        REQUIRE(out.TryPushBack(0x55));
        auto invalid = WriteCatalogBinary(CatalogSnapshot(), out);
        CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
        CHECK(out.IsEmpty());

        CatalogEntry unaccepted[] = {{{1, 1}, 1, "ok"}, {{1, 2}, 1, "draft"}};
        unaccepted[1].unaccepted = true;
        const CatalogEntry emptyTranslation[] = {{{1, 1}, 1, "ok"}, {{1, 2}, 1, ""}};
        auto draft = CatalogSnapshot::Create("fr", 1, Span<const CatalogEntry>(unaccepted));
        auto blank = CatalogSnapshot::Create("fr", 1, Span<const CatalogEntry>(emptyTranslation));
        REQUIRE(draft && blank);
        REQUIRE(out.TryPushBack(0x55));
        auto draftWritten = WriteCatalogBinary(draft.Value(), out);
        CHECK(!draftWritten && draftWritten.Error() == ErrorCode::InvalidArgument);
        CHECK(out.IsEmpty());
        REQUIRE(out.TryPushBack(0x55));
        auto blankWritten = WriteCatalogBinary(blank.Value(), out);
        CHECK(!blankWritten && blankWritten.Error() == ErrorCode::InvalidArgument);
        CHECK(out.IsEmpty());

        // culture는 BCP 47 정규화 표기 그대로여야 한다(Create는 opaque로 받는다).
        const CatalogEntry plain[] = {{{1, 1}, 1, "ok"}};
        const StringView unnormalized[] = {"fr_CA", "FR"};
        for (StringView culture : unnormalized) {
            auto loose = CatalogSnapshot::Create(culture, 1, Span<const CatalogEntry>(plain));
            REQUIRE(loose);
            REQUIRE(out.TryPushBack(0x55));
            auto looseWritten = WriteCatalogBinary(loose.Value(), out);
            CHECK(!looseWritten && looseWritten.Error() == ErrorCode::InvalidArgument);
            CHECK(out.IsEmpty());
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryHeaderAndLengthCorruption) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        Array<uint8> good = Build(GoodRaw(), allocator);
        CHECK(ReadError(good.View()) == ErrorCode::None);

        // 쓰기는 이 시험의 독립 인코더와 byte가 같다(머리 필드 순서·해시 범위 golden).
        const CatalogEntry entries[] = {{{1, 2}, 1, "c"}, {{1, 1}, 1, "ab"}};
        auto made = CatalogSnapshot::Create("fr", 1, Span<const CatalogEntry>(entries));
        REQUIRE(made);
        Array<uint8> written(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), written));
        CHECK(SameBytes(written, good));

        RawCatalog raw = GoodRaw();
        raw.magic = "RTXD";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        CHECK(ReadError(Span<const uint8>()) == ErrorCode::CorruptData);
        CHECK(ReadError(good.View().Left(CatalogBinaryHeaderBytes - 1)) == ErrorCode::CorruptData);

        raw = GoodRaw();
        raw.version = CatalogBinaryVersion + 1;
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::Unsupported);

        raw = GoodRaw();
        raw.flags = 2;
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        raw = GoodRaw();
        raw.reserved = 1;
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        // 표지 비트 없이 키 묶음만 있다.
        raw = GoodRaw();
        raw.keys = "key";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);

        // 길이 합과 파일 길이가 어긋난다(잘림·뒤 byte·항목 수 필드).
        CHECK(ReadError(good.View().Left(good.Size() - 1)) == ErrorCode::CorruptData);
        Array<uint8> trailing = Build(GoodRaw(), allocator);
        REQUIRE(trailing.TryPushBack(0));
        Rehash(trailing);
        CHECK(ReadError(trailing.View()) == ErrorCode::CorruptData);
        Array<uint8> counted = Build(GoodRaw(), allocator);
        counted[CountAt] = 3;
        CHECK(ReadError(counted.View()) == ErrorCode::CorruptData);

        // 내용 해시가 어긋난다(번역 byte 하나, 해시 byte 하나).
        Array<uint8> flipped = Build(GoodRaw(), allocator);
        flipped[flipped.Size() - 1] = 'd';
        CHECK(ReadError(flipped.View()) == ErrorCode::CorruptData);
        Array<uint8> hashFlipped = Build(GoodRaw(), allocator);
        hashFlipped[HashAt] ^= 1;
        CHECK(ReadError(hashFlipped.View()) == ErrorCode::CorruptData);

        // 해시는 머리 필드도 덮는다: 빈 catalog에서 HasCodeKeys를 켜도 길이 합은 맞지만 해시가
        // 어긋난다.
        RawCatalog emptyRaw;
        Array<uint8> emptyFile = Build(emptyRaw, allocator);
        CHECK(ReadError(emptyFile.View()) == ErrorCode::None);
        emptyFile[FlagsAt] = static_cast<uint8>(CatalogBinaryHasCodeKeys);
        CHECK(ReadError(emptyFile.View()) == ErrorCode::CorruptData);

        // 검사 순서(머리 → 길이 합 → 한도 → 해시 → 내용): 표지가 판보다, 길이 합이 한도보다,
        // 한도가 해시보다 먼저다.
        raw = GoodRaw();
        raw.magic = "RTXD";
        raw.version = CatalogBinaryVersion + 1;
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        CatalogLimits oneEntry;
        oneEntry.maxEntries = 1;
        CHECK(ReadError(good.View().Left(good.Size() - 1), oneEntry) == ErrorCode::CorruptData);
        CHECK(ReadError(hashFlipped.View(), oneEntry) == ErrorCode::CapacityExceeded);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryContentCorruption) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        RawCatalog raw = GoodRaw();
        raw.culture = "";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        raw = GoodRaw();
        raw.culture = "\xFF";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        // 정규화되지 않은 culture, 태그 한도(MaxCultureTagBytes)보다 긴 culture다.
        raw.culture = "fr_CA";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        char longCulture[MaxCultureTagBytes + 1];
        for (char& letter : longCulture) {
            letter = 'a';
        }

        raw.culture = StringView(longCulture, MaxCultureTagBytes + 1);
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);

        const TextId zeroId[] = {{0, 0}, {1, 2}};
        const TextId descending[] = {{1, 2}, {1, 1}};
        const TextId duplicate[] = {{1, 1}, {1, 1}};
        const Span<const TextId> idCases[] = {Span<const TextId>(zeroId),
                                              Span<const TextId>(descending),
                                              Span<const TextId>(duplicate)};
        for (Span<const TextId> ids : idCases) {
            raw = GoodRaw();
            raw.ids = ids;
            CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        }

        // 칸: revision 0, 첫 오프셋 빈틈, 겹침, 길이 0, 묶음 밖, 끝이 묶음보다 짧음, 글자 중간
        // 경계.
        const RawSlot noRevision[] = {{0, 0, 2}, {1, 2, 1}};
        const RawSlot gap[] = {{1, 1, 1}, {1, 2, 1}};
        const RawSlot overlap[] = {{1, 0, 2}, {1, 1, 2}};
        const RawSlot zeroLength[] = {{1, 0, 0}, {1, 0, 3}};
        const RawSlot outside[] = {{1, 0, 2}, {1, 2, 2}};
        const RawSlot shortEnd[] = {{1, 0, 1}, {1, 1, 1}};
        const Span<const RawSlot> slotCases[] = {
            Span<const RawSlot>(noRevision), Span<const RawSlot>(gap),
            Span<const RawSlot>(overlap),    Span<const RawSlot>(zeroLength),
            Span<const RawSlot>(outside),    Span<const RawSlot>(shortEnd)};
        for (Span<const RawSlot> slots : slotCases) {
            raw = GoodRaw();
            raw.slots = slots;
            CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        }

        // 묶음 전체는 올바른 UTF-8("é" + "c")이지만 칸 경계가 글자 중간이다.
        const RawSlot split[] = {{1, 0, 1}, {1, 1, 2}};
        raw = GoodRaw();
        raw.slots = Span<const RawSlot>(split);
        raw.translations = "\xC3\xA9"
                           "c";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        raw.translations = "a\xFF"
                           "c";
        const RawSlot invalidSlots[] = {{1, 0, 2}, {1, 2, 1}};
        raw.slots = Span<const RawSlot>(invalidSlots);
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryCodeKeysAreCheckedButNotLoaded) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        // 첫 항목은 코드 문구가 아니고(키 길이 0), 둘째는 코드 문구 OkKey → "OK"다.
        CodeRaw code;
        FillCodeRaw(code, OkKey, "cOK");
        Array<uint8> bytes = Build(code.raw, allocator);
        auto read = CatalogSnapshot::FromBinary(bytes.View(), 4);
        REQUIRE(read);
        CHECK(read.Value().EntryCount() == 2);
        auto text = Text::Localized(code.ids[1], code.slots[1].revision, "source");
        REQUIRE(text);
        auto shown = ResolveText(text.Value(), test::localization::ContextOf(read.Value()));
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == StringView("OK"));

        // 키 묶음은 snapshot에 없다: 다시 쓰면 키 없는 같은 내용의 파일이다.
        Array<uint8> rewritten(allocator);
        REQUIRE(WriteCatalogBinary(read.Value(), rewritten));
        RawCatalog plain = code.raw;
        plain.flags = 0;
        plain.keys = "";
        CHECK(SameBytes(rewritten, Build(plain, allocator)));

        // 키 묶음도 byte 한도에 든다(culture 2 + 번역 3 + 키 14).
        CatalogLimits limits;
        limits.maxTotalBytes = 19;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::None);
        limits.maxTotalBytes = 18;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::CapacityExceeded);

        // 키 칸도 빈틈·길이 0 칸의 오프셋·범위·끝 불일치·UTF-8을 검사한다(겹침은 번역 칸과 같은
        // 검사다 — 코드 문구 하나로는 겹칠 칸이 없다).
        const RawKeySlot gap[] = {{0, 0}, {1, 13}};
        const RawKeySlot misplacedEmpty[] = {{1, 0}, {1, 13}};
        const RawKeySlot outside[] = {{0, 0}, {0, 15}};
        const Span<const RawKeySlot> keyCases[] = {Span<const RawKeySlot>(gap),
                                                   Span<const RawKeySlot>(misplacedEmpty),
                                                   Span<const RawKeySlot>(outside)};
        for (Span<const RawKeySlot> slots : keyCases) {
            RawCatalog raw = code.raw;
            raw.keySlots = slots;
            CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        }

        // 키 묶음 끝에 칸이 가리키지 않는 byte가 남는다.
        RawCatalog trailingKey = code.raw;
        trailingKey.keys = "CatalogTest.Okx";
        CHECK(ReadError(Build(trailingKey, allocator).View()) == ErrorCode::CorruptData);
        RawCatalog invalidKey = code.raw;
        invalidKey.keys = "CatalogTest.O\xFF";
        CHECK(ReadError(Build(invalidKey, allocator).View()) == ErrorCode::CorruptData);

        // 항목이 없는데 키 묶음이 있다.
        RawCatalog keysOnly;
        keysOnly.flags = CatalogBinaryHasCodeKeys;
        keysOnly.keys = "x";
        CHECK(ReadError(Build(keysOnly, allocator).View()) == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryCodeKeyTableMatchesIndependentEncoder) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        CodeRaw code;
        FillCodeRaw(code, OkKey, "cOK");
        const CatalogEntry entries[] = {{CodeKeyTextId(OkKey), CodeTextSourceRevision("OK"), "OK"},
                                        {PlainId, 1, "c"}};
        auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
        REQUIRE(made);
        const StringView keys[] = {OkKey};
        Array<uint8> written(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(keys), written));
        CHECK(SameBytes(written, Build(code.raw, allocator)));

        // 코드 문구 키가 없어도 원문 언어 catalog면 HasCodeKeys를 켜고 키 칸은 모두 길이 0이다.
        Array<uint8> noKeys(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(), noKeys));
        CHECK(noKeys[FlagsAt] == CatalogBinaryHasCodeKeys);
        const RawKeySlot empty[] = {{0, 0}, {0, 0}};
        RawCatalog emptyRaw = code.raw;
        emptyRaw.keySlots = Span<const RawKeySlot>(empty);
        emptyRaw.keys = "";
        CHECK(SameBytes(noKeys, Build(emptyRaw, allocator)));
        CHECK(ReadError(noKeys.View()) == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryCodeKeyOrderFollowsIdsNotInput) {
    constexpr StringView AlphaKey = "CatalogTest.Alpha";
    constexpr StringView BetaKey = "CatalogTest.Beta";
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const CatalogEntry entries[] = {
            {CodeKeyTextId(AlphaKey), CodeTextSourceRevision("A1"), "A1"},
            {CodeKeyTextId(BetaKey), CodeTextSourceRevision("B22"), "B22"},
            {PlainId, 1, "c"}};
        auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
        REQUIRE(made);
        const StringView forward[] = {AlphaKey, BetaKey};
        const StringView backward[] = {BetaKey, AlphaKey};
        Array<uint8> forwardBytes(allocator);
        Array<uint8> backwardBytes(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(forward), forwardBytes));
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(backward), backwardBytes));
        CHECK(SameBytes(forwardBytes, backwardBytes));

        // 손으로 id 순(PlainId, 그다음 두 코드 문구의 id 순)으로 만든 파일과 같다.
        const bool alphaFirst = GuidLess(CodeKeyTextId(AlphaKey), CodeKeyTextId(BetaKey));
        const StringView firstKey = alphaFirst ? AlphaKey : BetaKey;
        const StringView secondKey = alphaFirst ? BetaKey : AlphaKey;
        const StringView firstSource = alphaFirst ? StringView("A1") : StringView("B22");
        const StringView secondSource = alphaFirst ? StringView("B22") : StringView("A1");
        const uint32 firstSourceBytes = static_cast<uint32>(firstSource.ByteCount());
        const uint32 firstKeyBytes = static_cast<uint32>(firstKey.ByteCount());
        const TextId ids[] = {PlainId, CodeKeyTextId(firstKey), CodeKeyTextId(secondKey)};
        const RawSlot slots[] = {{1, 0, 1},
                                 {CodeTextSourceRevision(firstSource), 1, firstSourceBytes},
                                 {CodeTextSourceRevision(secondSource), 1 + firstSourceBytes,
                                  static_cast<uint32>(secondSource.ByteCount())}};
        const RawKeySlot keySlots[] = {{0, 0},
                                       {0, firstKeyBytes},
                                       {firstKeyBytes, static_cast<uint32>(secondKey.ByteCount())}};
        RawCatalog raw;
        raw.flags = CatalogBinaryHasCodeKeys;
        raw.culture = "en";
        raw.ids = Span<const TextId>(ids);
        raw.slots = Span<const RawSlot>(slots);
        raw.keySlots = Span<const RawKeySlot>(keySlots);
        raw.translations = alphaFirst ? StringView("cA1B22") : StringView("cB22A1");
        raw.keys = alphaFirst ? StringView("CatalogTest.AlphaCatalogTest.Beta")
                              : StringView("CatalogTest.BetaCatalogTest.Alpha");
        CHECK(SameBytes(forwardBytes, Build(raw, allocator)));

        // 키 칸이 겹치면(둘째 키가 첫 키의 마지막 byte에서 시작) 손상이다.
        const RawKeySlot overlap[] = {
            {0, 0},
            {0, firstKeyBytes},
            {firstKeyBytes - 1, static_cast<uint32>(secondKey.ByteCount()) + 1}};
        raw.keySlots = Span<const RawKeySlot>(overlap);
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryCodeKeyWriteErrors) {
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const char nulBytes[] = {'O', '\0', 'K'};
        const StringView nul(nulBytes, sizeof(nulBytes));
        char longBytes[MaxTextLiteralBytes + 1];
        for (char& letter : longBytes) {
            letter = 'x';
        }

        const StringView longest(longBytes, MaxTextLiteralBytes);
        const StringView tooLong(longBytes, MaxTextLiteralBytes + 1);
        const CatalogEntry entries[] = {
            {CodeKeyTextId(OkKey), CodeTextSourceRevision("OK"), "OK"},
            {CodeKeyTextId("CatalogTest.Nul"), CodeTextSourceRevision(nul), nul},
            {CodeKeyTextId("CatalogTest.Longest"), CodeTextSourceRevision(longest), longest},
            {CodeKeyTextId("CatalogTest.TooLong"), CodeTextSourceRevision(tooLong), tooLong},
            {CodeKeyTextId("CatalogTest.Stale"), CodeTextSourceRevision("Stale") + 1, "Stale"},
            {PlainId, 1, "c"}};
        auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
        REQUIRE(made);

        const StringView fine[] = {"CatalogTest.Longest", OkKey};
        const StringView badKey[] = {"CatalogTest..Ok"};
        const StringView absent[] = {"CatalogTest.Absent"};
        const StringView withNul[] = {"CatalogTest.Nul"};
        const StringView overLimit[] = {"CatalogTest.TooLong"};
        const StringView stale[] = {"CatalogTest.Stale"};
        const StringView twice[] = {OkKey, OkKey};
        // 키마다의 오류는 입력 순서로 정하고, 같은 키는 그 검사를 모두 마친 뒤에 본다.
        const StringView badThenAbsent[] = {"CatalogTest..Ok", "CatalogTest.Absent"};
        const StringView absentThenBad[] = {"CatalogTest.Absent", "CatalogTest..Ok"};
        const StringView twiceThenStale[] = {OkKey, OkKey, "CatalogTest.Stale"};
        struct WriteCase {
            Span<const StringView> keys;
            ErrorCode expected = ErrorCode::None;
        };

        const WriteCase cases[] = {
            {Span<const StringView>(fine), ErrorCode::None},
            {Span<const StringView>(badKey), ErrorCode::InvalidArgument},
            {Span<const StringView>(absent), ErrorCode::NotFound},
            {Span<const StringView>(withNul), ErrorCode::InvalidArgument},
            {Span<const StringView>(overLimit), ErrorCode::InvalidArgument},
            {Span<const StringView>(stale), ErrorCode::InvalidArgument},
            {Span<const StringView>(twice), ErrorCode::AlreadyExists},
            {Span<const StringView>(badThenAbsent), ErrorCode::InvalidArgument},
            {Span<const StringView>(absentThenBad), ErrorCode::NotFound},
            {Span<const StringView>(twiceThenStale), ErrorCode::InvalidArgument}};
        for (const WriteCase& writeCase : cases) {
            Array<uint8> out(allocator);
            REQUIRE(out.TryPushBack(0x55));
            auto written = WriteCatalogBinary(made.Value(), writeCase.keys, out);
            CHECK((written ? ErrorCode::None : written.Error()) == writeCase.expected);
            if (written) {
                CHECK(ReadError(out.View()) == ErrorCode::None);
            } else {
                CHECK(out.IsEmpty());
            }
        }

        // 임시 키 표(1번째)와 out(2번째) 할당 실패는 OutOfMemory이고 out은 비어 있다.
        test::NFailAllocator failing(allocator);
        const StringView one[] = {OkKey};
        for (uint64 nth = 1; nth <= 2; ++nth) {
            Array<uint8> out(failing);
            failing.FailOnAttempt(nth);
            auto written = WriteCatalogBinary(made.Value(), Span<const StringView>(one), out);
            failing.DisableFailure();
            CHECK(!written && written.Error() == ErrorCode::OutOfMemory);
            CHECK(out.IsEmpty());
        }

        {
            Array<uint8> out(failing);
            REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(one), out));
            CHECK(failing.Attempts() == 2);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryCodeKeyReadCorruption) {
    CatalogRegistryScope registry;
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const CodeTextSource sentinel[] = {{"CatalogTest.Sentinel", "Kept"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(sentinel)));
        {
            CodeRaw code;
            FillCodeRaw(code, OkKey, "cOK");
            CHECK(ReadError(Build(code.raw, allocator).View()) == ErrorCode::None);
        }

        // 키 문법 위반(id는 그 키에서 나왔다).
        {
            CodeRaw code;
            FillCodeRaw(code, "CatalogTest..Ok", "cOK");
            CHECK(BothCorrupt(Build(code.raw, allocator).View()));
        }

        // 키와 id가 어긋난다.
        {
            CodeRaw code;
            FillCodeRaw(code, OkKey, "cOK");
            code.ids[1] = CodeKeyTextId("CatalogTest.No");
            REQUIRE(GuidLess(PlainId, code.ids[1]));
            CHECK(BothCorrupt(Build(code.raw, allocator).View()));
        }

        // revision이 원문과 어긋난다(원문이 아닌 번역 — 원문 언어 catalog가 아니다).
        {
            CodeRaw code;
            FillCodeRaw(code, OkKey, "cOK");
            code.slots[1].revision += 1;
            CHECK(BothCorrupt(Build(code.raw, allocator).View()));
        }

        // 원문에 NUL이 있다(revision은 그 원문에서 나왔다).
        {
            const char nulBytes[] = {'c', 'O', '\0', 'K'};
            CodeRaw code;
            FillCodeRaw(code, OkKey, StringView(nulBytes, sizeof(nulBytes)));
            CHECK(BothCorrupt(Build(code.raw, allocator).View()));
        }

        // 원문이 MaxTextLiteralBytes와 같으면 읽고 넘으면 손상이다.
        {
            char longBytes[MaxTextLiteralBytes + 2];
            for (char& letter : longBytes) {
                letter = 'x';
            }

            longBytes[0] = 'c';
            CodeRaw longest;
            FillCodeRaw(longest, OkKey, StringView(longBytes, MaxTextLiteralBytes + 1));
            CHECK(ReadError(Build(longest.raw, allocator).View()) == ErrorCode::None);
            CodeRaw tooLong;
            FillCodeRaw(tooLong, OkKey, StringView(longBytes, MaxTextLiteralBytes + 2));
            CHECK(BothCorrupt(Build(tooLong.raw, allocator).View()));
        }

        CHECK(CodeTextRegistrySize() == 1);
        auto kept = Text::CodeLiteral("CatalogTest.Sentinel", "Stored");
        REQUIRE(kept);
        CHECK(IsCodeLiteralOf(kept.Value(), "CatalogTest.Sentinel", "Kept"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryFillsTheCodeTextRegistry) {
    CatalogRegistryScope registry;
    SystemAllocator logAllocator;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    CatalogLevelCounter sink;
    LogSystem logs(logAllocator, config);
    REQUIRE(logs.AddSink(sink) && logs.Start());
    SystemAllocator allocator;
    {
        ScopedTextAllocatorOverride scope(allocator);
        const CodeTextSource sentinel[] = {{"CatalogTest.Sentinel", "Kept"}};
        REQUIRE(SetCodeTextRegistry(Span<const CodeTextSource>(sentinel)));
        const CatalogEntry entries[] = {
            {CodeKeyTextId(OkKey), CodeTextSourceRevision("OK"), "OK"},
            {CodeKeyTextId("CatalogTest.Hello"), CodeTextSourceRevision("Hello"), "Hello"},
            {PlainId, 1, "c"}};
        auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
        REQUIRE(made);
        const StringView keys[] = {"CatalogTest.Hello", OkKey};
        Array<uint8> bytes(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(keys), bytes));

        // 등록부를 통째 바꾼다: 코드 문구만 들고(비코드 항목은 없다), 저장된 CodeLiteral이 파일
        // 원문을 보이며, 앞 항목은 없다.
        REQUIRE(SetCodeTextRegistryFromCatalog(bytes.View(), "en"));
        CHECK(CodeTextRegistrySize() == 2);
        {
            auto ok = Text::CodeLiteral(OkKey, "Stored");
            auto hello = Text::CodeLiteral("CatalogTest.Hello", "Stored");
            auto gone = Text::CodeLiteral("CatalogTest.Sentinel", "Stored");
            REQUIRE(ok && hello && gone);
            CHECK(IsCodeLiteralOf(ok.Value(), OkKey, "OK"));
            CHECK(IsCodeLiteralOf(hello.Value(), "CatalogTest.Hello", "Hello"));
            CHECK(IsCodeLiteralOf(gone.Value(), "CatalogTest.Sentinel", "Stored"));
        }

        // 실패하면 등록부는 그대로다: 원문 언어 인자가 정규화 표기가 아님, 다른 언어 파일, 키 표
        // 없는 파일, 판, 한도, 한도 상한, 손상.
        CHECK(FillError(bytes.View(), {}, "EN") == ErrorCode::InvalidArgument);
        CHECK(FillError(bytes.View(), {}, "") == ErrorCode::InvalidArgument);
        CHECK(FillError(bytes.View(), {}, "fr") == ErrorCode::CorruptData);
        auto french = CatalogSnapshot::Create("fr", 1, Span<const CatalogEntry>(entries));
        REQUIRE(french);
        Array<uint8> frenchBytes(allocator);
        REQUIRE(WriteCatalogBinary(french.Value(), Span<const StringView>(keys), frenchBytes));
        CHECK(FillError(frenchBytes.View()) == ErrorCode::CorruptData);
        Array<uint8> plain(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), plain));
        CHECK(FillError(plain.View()) == ErrorCode::InvalidArgument);
        Array<uint8> versioned(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(keys), versioned));
        versioned[VersionAt] = static_cast<uint8>(CatalogBinaryVersion + 1);
        CHECK(FillError(versioned.View()) == ErrorCode::Unsupported);
        CatalogLimits twoEntries;
        twoEntries.maxEntries = 2;
        CHECK(FillError(bytes.View(), twoEntries) == ErrorCode::CapacityExceeded);
        CatalogLimits aboveMaximum;
        aboveMaximum.maxTotalBytes = MaxCatalogBytes + 1;
        CHECK(FillError(bytes.View(), aboveMaximum) == ErrorCode::InvalidArgument);
        Array<uint8> flipped(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(keys), flipped));
        flipped[flipped.Size() - 1] ^= 1;
        CHECK(FillError(flipped.View()) == ErrorCode::CorruptData);
        CHECK(CodeTextRegistrySize() == 2);
        {
            auto ok = Text::CodeLiteral(OkKey, "Stored");
            REQUIRE(ok);
            CHECK(IsCodeLiteralOf(ok.Value(), OkKey, "OK"));
        }

        // 코드 문구가 없는 원문 언어 catalog는 등록부를 비우고 채움 상태로 둔다: 못 찾은 키는
        // 지운 문구라 Error다(Warning이 아니다).
        Array<uint8> noCode(allocator);
        REQUIRE(WriteCatalogBinary(made.Value(), Span<const StringView>(), noCode));
        REQUIRE(SetCodeTextRegistryFromCatalog(noCode.View(), "en"));
        CHECK(CodeTextRegistrySize() == 0);
        {
            LogInstallScope installed(logs);
            auto missing = Text::CodeLiteral("CatalogTest.Missing", "Stored");
            REQUIRE(missing);
            CHECK(IsCodeLiteralOf(missing.Value(), "CatalogTest.Missing", "Stored"));
            (void)logs.Pump();
            CHECK(sink.errors == 1 && sink.warnings == 0);
        }
    }

    logs.Stop();
    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(CatalogBinaryAllocationFailuresLeaveNothing) {
    SystemAllocator backing;
    test::NFailAllocator failing(backing);
    {
        Array<uint8> bytes(backing);
        {
            ScopedTextAllocatorOverride scope(backing);
            const CatalogEntry entries[] = {{{3, 1}, 1, "three"}, {{1, 1}, 1, "one"}};
            auto made = CatalogSnapshot::Create("en", 1, Span<const CatalogEntry>(entries));
            REQUIRE(made);
            REQUIRE(WriteCatalogBinary(made.Value(), bytes));

            // 쓰기 out의 할당 실패는 OutOfMemory이고 out은 비어 있다.
            Array<uint8> out(failing);
            failing.FailOnAttempt(1);
            auto written = WriteCatalogBinary(made.Value(), out);
            failing.DisableFailure();
            CHECK(!written && written.Error() == ErrorCode::OutOfMemory);
            CHECK(out.IsEmpty());
        }

        const usize before = backing.Stats().liveAllocations;
        ScopedTextAllocatorOverride scope(failing);
        failing.DisableFailure();
        {
            auto read = CatalogSnapshot::FromBinary(bytes.View(), 1);
            REQUIRE(read);
        }

        const uint64 attempts = failing.Attempts();
        REQUIRE(attempts > 0);
        for (uint64 nth = 1; nth <= attempts; ++nth) {
            failing.FailOnAttempt(nth);
            auto read = CatalogSnapshot::FromBinary(bytes.View(), 1);
            failing.DisableFailure();
            CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
            CHECK(backing.Stats().liveAllocations == before);
        }

        // 손상 파일은 할당 전에 거부하므로 allocator가 모두 실패해도 CorruptData다.
        const TextId descending[] = {{1, 2}, {1, 1}};
        RawCatalog raw = GoodRaw();
        raw.ids = Span<const TextId>(descending);
        Array<uint8> corrupt = Build(raw, backing);
        failing.FailFromAttempt(1);
        auto rejected = CatalogSnapshot::FromBinary(corrupt.View(), 1);
        failing.DisableFailure();
        CHECK(!rejected && rejected.Error() == ErrorCode::CorruptData);
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace catalog_binary_tests_file
