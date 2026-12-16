#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CultureTag.h>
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
        // 첫 항목은 코드 문구(키 "Ui.Ok"), 둘째는 아니다(길이 0).
        const RawKeySlot keySlots[] = {{0, 5}, {5, 0}};
        RawCatalog raw = GoodRaw();
        raw.flags = CatalogBinaryHasCodeKeys;
        raw.keySlots = Span<const RawKeySlot>(keySlots);
        raw.keys = "Ui.Ok";
        Array<uint8> bytes = Build(raw, allocator);
        auto read = CatalogSnapshot::FromBinary(bytes.View(), 4);
        REQUIRE(read);
        CHECK(read.Value().EntryCount() == 2);
        auto text = Text::Localized({1, 2}, 1, "source");
        REQUIRE(text);
        auto shown = ResolveText(text.Value(), test::localization::ContextOf(read.Value()));
        REQUIRE(shown);
        CHECK(shown.Value().value.View() == StringView("c"));

        // 키 묶음은 snapshot에 없다: 다시 쓰면 키 없는 같은 내용의 파일이다.
        Array<uint8> rewritten(allocator);
        REQUIRE(WriteCatalogBinary(read.Value(), rewritten));
        CHECK(SameBytes(rewritten, Build(GoodRaw(), allocator)));

        // 키 묶음도 byte 한도에 든다(culture 2 + 번역 3 + 키 5).
        CatalogLimits limits;
        limits.maxTotalBytes = 10;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::None);
        limits.maxTotalBytes = 9;
        CHECK(ReadError(bytes.View(), limits) == ErrorCode::CapacityExceeded);

        // 키 칸도 빈틈·겹침·길이 0 칸의 오프셋·범위·끝 불일치·UTF-8을 검사한다.
        const RawKeySlot gap[] = {{1, 4}, {5, 0}};
        const RawKeySlot overlap[] = {{0, 5}, {4, 1}};
        const RawKeySlot emptyBehind[] = {{0, 5}, {0, 0}};
        const RawKeySlot outside[] = {{0, 6}, {6, 0}};
        const RawKeySlot shortEnd[] = {{0, 4}, {4, 0}};
        const Span<const RawKeySlot> keyCases[] = {
            Span<const RawKeySlot>(gap), Span<const RawKeySlot>(overlap),
            Span<const RawKeySlot>(emptyBehind), Span<const RawKeySlot>(outside),
            Span<const RawKeySlot>(shortEnd)};
        for (Span<const RawKeySlot> slots : keyCases) {
            raw.keySlots = slots;
            CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);
        }

        raw.keySlots = Span<const RawKeySlot>(keySlots);
        raw.keys = "Ui.O\xFF";
        CHECK(ReadError(Build(raw, allocator).View()) == ErrorCode::CorruptData);

        // 항목이 없는데 키 묶음이 있다.
        RawCatalog keysOnly;
        keysOnly.flags = CatalogBinaryHasCodeKeys;
        keysOnly.keys = "x";
        CHECK(ReadError(Build(keysOnly, allocator).View()) == ErrorCode::CorruptData);
    }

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
