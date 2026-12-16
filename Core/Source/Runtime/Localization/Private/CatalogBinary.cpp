#include "LocalizationInternal.h"
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Algorithms.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Localization/CatalogBinary.h>
#include <Localization/CodeTextId.h>
#include <Localization/CodeTextRegistry.h>
#include <Localization/Loc.h>

namespace rocks {
namespace {

constexpr uint8 CatalogBinaryMagic[] = {'R', 'T', 'X', 'C'};
// 표지 뒤 uint32 필드 수다(판·표지 비트·항목 수·culture·번역·키 byte 수·예약).
constexpr usize CatalogBinaryHeaderWords = 7;
// 머리 안 내용 해시의 위치다. 해시는 이 앞 byte(표지·필드)와 머리 뒤 모든 byte를 덮는다.
constexpr usize CatalogBinaryHashOffset = 32;
// 항목마다의 id(high·low)·칸(revision·오프셋·길이)·키 칸(오프셋·길이) byte다.
constexpr uint64 CatalogBinaryIdBytes = 16;
constexpr uint64 CatalogBinarySlotBytes = 16;
constexpr uint64 CatalogBinaryKeySlotBytes = 8;

static_assert(sizeof(CatalogBinaryMagic) + CatalogBinaryHeaderWords * sizeof(uint32) ==
              CatalogBinaryHashOffset);
static_assert(CatalogBinaryHashOffset + ContentHash::Bytes == CatalogBinaryHeaderBytes);
static_assert(CatalogBinaryIdBytes + CatalogBinarySlotBytes + CatalogBinaryKeySlotBytes ==
              CatalogBinaryMaxEntryTableBytes);

// 머리·한도·해시·내용 검사를 모두 마친 파일의 구획이다. 할당하지 않고 모든 뷰가 파일을 빌린다
// (FromBinary와 SetCodeTextRegistryFromCatalog가 같은 검사를 쓴다 — 7.6절 "LZ5b1b 구현 규칙").
struct CatalogBinaryLayout {
    uint32 count = 0;
    bool hasKeys = false;
    StringView culture;
    ByteReader ids;
    ByteReader slots;
    // hasKeys가 아니면 비어 있다.
    ByteReader keySlots;
    Span<const uint8> translations;
    Span<const uint8> keys;
};

StringView CatalogBinaryText(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

Result<CatalogBinaryLayout> CatalogBinaryCorrupt() noexcept {
    return Result<CatalogBinaryLayout>::Failure(ErrorCode::CorruptData);
}

// 파일의 내용 해시다(머리의 해시 앞 byte + 머리 뒤 모든 byte).
ContentHash CatalogBinaryHash(Span<const uint8> file) noexcept {
    Blake3Hasher hasher;
    hasher.Update(file.Left(CatalogBinaryHashOffset));
    hasher.Update(file.Mid(CatalogBinaryHeaderBytes));
    return hasher.Finish();
}

// culture가 BCP 47 정규화 표기 그대로다(CultureTag::Parse 결과와 같은 byte — 언어 사슬 대조가
// 조용히 어긋나지 않게).
bool CatalogBinaryCultureCanonical(StringView culture) noexcept {
    auto parsed = CultureTag::Parse(culture);
    return parsed && parsed.Value().View() == culture;
}

// 코드 문구 항목의 번역(= 원문 언어의 지금 원문)이 등록부 원문 규칙과 revision을 지킨다. 비어
// 있지 않음·UTF-8은 칸 검사가 이미 본다.
bool CatalogBinaryCodeSourceValid(StringView source, uint64 sourceRevision) noexcept {
    return source.ByteCount() <= MaxTextLiteralBytes &&
           !platform::FindByte(source.Data(), '\0', source.ByteCount()) &&
           sourceRevision == CodeTextSourceRevision(source);
}

// 이어진 칸 배열(번역·키 — 7.6절 "LZ5b1a 구현 규칙")의 칸 하나를 검사한다. running은 앞 칸의
// 끝(언제나 pool 크기 이하)이고 성공하면 이 칸의 끝으로 바뀐다.
bool CatalogBinarySlotValid(uint32 offset, uint32 length, Span<const uint8> pool,
                            uint64& running) noexcept {
    if (offset != running || length > pool.Size() - running) {
        return false;
    }

    if (!CatalogBinaryText(pool.Slice(offset, length)).ValidateUtf8()) {
        return false;
    }

    running += length;
    return true;
}

// 파일을 할당 없이 모두 검사한다(손상 파일의 오류가 allocator 상태와 상관없이 CorruptData다 —
// Create도 할당 전에 오류를 정한다). 순서: 한도 인자 → 머리 → 길이 합 → 한도 → 해시 → 내용.
Result<CatalogBinaryLayout> ParseCatalogBinary(Span<const uint8> bytes,
                                               CatalogLimits limits) noexcept {
    if (limits.maxEntries > MaxCatalogEntries || limits.maxTotalBytes > MaxCatalogBytes) {
        return Result<CatalogBinaryLayout>::Failure(ErrorCode::InvalidArgument);
    }

    if (bytes.Size() < CatalogBinaryHeaderBytes) {
        return CatalogBinaryCorrupt();
    }

    ByteReader header(bytes.Left(CatalogBinaryHeaderBytes));
    const Span<const uint8> magic = header.Take(sizeof(CatalogBinaryMagic));
    const uint32 version = header.ReadU32LE();
    const uint32 flags = header.ReadU32LE();
    const uint32 count = header.ReadU32LE();
    const uint32 cultureBytes = header.ReadU32LE();
    const uint32 translationBytes = header.ReadU32LE();
    const uint32 keyBytes = header.ReadU32LE();
    const uint32 reservedField = header.ReadU32LE();
    const Span<const uint8> storedHash = header.Take(ContentHash::Bytes);
    if (header.Failed()) {
        platform::Fatal("Catalog binary header read past its checked size");
    }

    for (usize index = 0; index < sizeof(CatalogBinaryMagic); ++index) {
        if (magic[index] != CatalogBinaryMagic[index]) {
            return CatalogBinaryCorrupt();
        }
    }

    if (version != CatalogBinaryVersion) {
        return Result<CatalogBinaryLayout>::Failure(ErrorCode::Unsupported);
    }

    const bool hasKeys = (flags & CatalogBinaryHasCodeKeys) != 0;
    if ((flags & ~CatalogBinaryHasCodeKeys) != 0 || reservedField != 0 ||
        (!hasKeys && keyBytes != 0)) {
        return CatalogBinaryCorrupt();
    }

    // 필드가 모두 uint32라 uint64 합은 넘치지 않는다(2^38 아래).
    const uint64 keySlotBytes = hasKeys ? count * CatalogBinaryKeySlotBytes : 0;
    const uint64 expected = CatalogBinaryHeaderBytes + uint64{cultureBytes} +
                            count * (CatalogBinaryIdBytes + CatalogBinarySlotBytes) + keySlotBytes +
                            translationBytes + keyBytes;
    if (expected != bytes.Size()) {
        return CatalogBinaryCorrupt();
    }

    // 키 묶음도 메모리 한도에 든다(원문 언어 catalog는 키를 등록부에 올린다).
    if (count > limits.maxEntries ||
        uint64{cultureBytes} + translationBytes + keyBytes > limits.maxTotalBytes) {
        return Result<CatalogBinaryLayout>::Failure(ErrorCode::CapacityExceeded);
    }

    const ContentHash hash = CatalogBinaryHash(bytes);
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        if (storedHash[index] != hash.bytes[index]) {
            return CatalogBinaryCorrupt();
        }
    }

    CatalogBinaryLayout layout;
    layout.count = count;
    layout.hasKeys = hasKeys;
    ByteReader sections(bytes.Mid(CatalogBinaryHeaderBytes));
    layout.culture = CatalogBinaryText(sections.Take(cultureBytes));
    layout.ids = sections.Sub(count * CatalogBinaryIdBytes);
    layout.slots = sections.Sub(count * CatalogBinarySlotBytes);
    layout.keySlots = sections.Sub(keySlotBytes);
    layout.translations = sections.Take(translationBytes);
    layout.keys = sections.Take(keyBytes);
    if (sections.Failed() || !sections.AtEnd()) {
        platform::Fatal("Catalog binary sections do not match the checked size");
    }

    if (layout.culture.IsEmpty() || !layout.culture.ValidateUtf8() ||
        !CatalogBinaryCultureCanonical(layout.culture)) {
        return CatalogBinaryCorrupt();
    }

    ByteReader idCheck = layout.ids;
    ByteReader slotCheck = layout.slots;
    ByteReader keySlotCheck = layout.keySlots;
    TextId previous;
    uint64 translationEnd = 0;
    uint64 keyEnd = 0;
    for (uint32 index = 0; index < count; ++index) {
        TextId id;
        id.high = idCheck.ReadU64LE();
        id.low = idCheck.ReadU64LE();
        if (id == TextId{} || (index > 0 && !GuidLess(previous, id))) {
            return CatalogBinaryCorrupt();
        }

        previous = id;
        const uint64 sourceRevision = slotCheck.ReadU64LE();
        const uint32 offset = slotCheck.ReadU32LE();
        const uint32 length = slotCheck.ReadU32LE();
        if (sourceRevision == 0 || length == 0 ||
            !CatalogBinarySlotValid(offset, length, layout.translations, translationEnd)) {
            return CatalogBinaryCorrupt();
        }

        if (!hasKeys) {
            continue;
        }

        const uint32 keyOffset = keySlotCheck.ReadU32LE();
        const uint32 keyLength = keySlotCheck.ReadU32LE();
        if (!CatalogBinarySlotValid(keyOffset, keyLength, layout.keys, keyEnd)) {
            return CatalogBinaryCorrupt();
        }

        // 키가 있는 항목은 코드 문구다: id는 키에서 나오고 번역은 키의 지금 원문이다.
        if (keyLength != 0) {
            const StringView key = CatalogBinaryText(layout.keys.Slice(keyOffset, keyLength));
            const StringView source = CatalogBinaryText(layout.translations.Slice(offset, length));
            if (!IsValidTextKey(key) || CodeKeyTextId(key) != id ||
                !CatalogBinaryCodeSourceValid(source, sourceRevision)) {
                return CatalogBinaryCorrupt();
            }
        }
    }

    if (translationEnd != translationBytes || keyEnd != keyBytes) {
        return CatalogBinaryCorrupt();
    }

    return Result<CatalogBinaryLayout>::Success(Move(layout));
}

// 두 WriteCatalogBinary의 몸통이다. codeKeys가 null이면 키 표 없이 쓴다.
Result<void> WriteCatalogBinaryWith(const CatalogSnapshot& snapshot,
                                    const Span<const StringView>* codeKeys,
                                    Array<uint8>& out) noexcept {
    out.Clear();
    const detail::CatalogData* data = detail::CatalogAccess::Data(snapshot);
    if (!data || !CatalogBinaryCultureCanonical(data->culture.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 칸은 Create·FromBinary가 id 순으로 빈틈 없이 잇는다(읽기 규칙과 같다). 어기면 snapshot을
    // 만든 쪽의 내부 오류다.
    uint64 running = 0;
    for (const detail::CatalogSlot& slot : data->slots) {
        if (slot.unaccepted != 0 || slot.length == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (slot.offset != running) {
            platform::Fatal("Catalog snapshot slots are not contiguous");
        }

        running += slot.length;
    }

    if (running != data->translations.ByteCount()) {
        platform::Fatal("Catalog snapshot slots do not cover the translation bytes");
    }

    const usize count = data->ids.Size();
    const StringView translations = data->translations.View();
    // 키 표: 항목 index → 코드 문구 키(빈 뷰는 코드 문구가 아닌 항목). 할당 전에 키마다의 오류를
    // 모두 정하고(입력 순서), 그 뒤 표를 채우며 같은 키를 찾는다.
    Array<StringView> keyOf(out.GetAllocator());
    if (codeKeys) {
        for (const StringView& key : *codeKeys) {
            if (!IsValidTextKey(key)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const usize index = algo::BinarySearch(data->ids.View(), CodeKeyTextId(key), GuidLess);
            if (index == algo::NotFound) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            const detail::CatalogSlot& slot = data->slots[index];
            if (!CatalogBinaryCodeSourceValid(translations.SliceBytes(slot.offset, slot.length),
                                              slot.sourceRevision)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto resized = keyOf.TryResize(count); !resized) {
            return resized;
        }

        for (const StringView& key : *codeKeys) {
            const usize index = algo::BinarySearch(data->ids.View(), CodeKeyTextId(key), GuidLess);
            if (!keyOf[index].IsEmpty()) {
                return Result<void>::Failure(ErrorCode::AlreadyExists);
            }

            keyOf[index] = key;
        }
    }

    // Create·FromBinary 한도(항목 1M, byte 256 MiB)라 모든 수가 uint32에 들고 합이 넘치지 않는다.
    // 키는 항목마다 MaxTextKeyBytes 이하라 키 묶음도 uint32에 든다.
    static_assert(MaxCatalogEntries <= NumericLimits<uint32>::Max());
    static_assert(MaxCatalogBytes <= NumericLimits<uint32>::Max());
    static_assert(uint64{MaxCatalogEntries} * MaxTextKeyBytes <= NumericLimits<uint32>::Max());
    uint64 keyBytes = 0;
    for (const StringView& key : keyOf) {
        keyBytes += key.ByteCount();
    }

    const usize cultureBytes = data->culture.ByteCount();
    const usize translationBytes = data->translations.ByteCount();
    // 읽기는 culture+번역+키를 한도(상한 MaxCatalogBytes)에 견주므로 그보다 큰 파일은 어떤 한도로도
    // 읽을 수 없다. 쓰기도 같은 합을 거부한다(Create는 키를 모른다).
    if (uint64{cultureBytes} + translationBytes + keyBytes > MaxCatalogBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const usize keySlotBytes = codeKeys ? count * CatalogBinaryKeySlotBytes : 0;
    const usize total = CatalogBinaryHeaderBytes + cultureBytes +
                        count * (CatalogBinaryIdBytes + CatalogBinarySlotBytes) + keySlotBytes +
                        translationBytes + keyBytes;
    auto reserved = out.TryReserve(total);
    if (!reserved) {
        return reserved;
    }

    const uint8 emptyHash[ContentHash::Bytes] = {};
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(CatalogBinaryMagic));
    writer.WriteU32LE(CatalogBinaryVersion);
    writer.WriteU32LE(codeKeys ? CatalogBinaryHasCodeKeys : 0u);
    writer.WriteU32LE(static_cast<uint32>(count));
    writer.WriteU32LE(static_cast<uint32>(cultureBytes));
    writer.WriteU32LE(static_cast<uint32>(translationBytes));
    writer.WriteU32LE(static_cast<uint32>(keyBytes));
    writer.WriteU32LE(0);
    writer.WriteBytes(Span<const uint8>(emptyHash));
    writer.WriteBytes(
        Span<const uint8>(reinterpret_cast<const uint8*>(data->culture.Data()), cultureBytes));
    for (const TextId& id : data->ids) {
        writer.WriteU64LE(id.high);
        writer.WriteU64LE(id.low);
    }

    for (const detail::CatalogSlot& slot : data->slots) {
        writer.WriteU64LE(slot.sourceRevision);
        writer.WriteU32LE(slot.offset);
        writer.WriteU32LE(slot.length);
    }

    uint64 keyOffset = 0;
    for (const StringView& key : keyOf) {
        writer.WriteU32LE(static_cast<uint32>(keyOffset));
        writer.WriteU32LE(static_cast<uint32>(key.ByteCount()));
        keyOffset += key.ByteCount();
    }

    writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(data->translations.Data()),
                                        translationBytes));
    for (const StringView& key : keyOf) {
        writer.WriteBytes(
            Span<const uint8>(reinterpret_cast<const uint8*>(key.Data()), key.ByteCount()));
    }

    if (auto status = writer.Status(); !status) {
        out.Clear();
        return status;
    }

    if (out.Size() != total) {
        platform::Fatal("Catalog binary size does not match its layout");
    }

    const ContentHash hash = CatalogBinaryHash(out.View());
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        out[CatalogBinaryHashOffset + index] = hash.bytes[index];
    }

    return Result<void>::Success();
}

} // namespace

Result<void> WriteCatalogBinary(const CatalogSnapshot& snapshot, Array<uint8>& out) noexcept {
    return WriteCatalogBinaryWith(snapshot, nullptr, out);
}

Result<void> WriteCatalogBinary(const CatalogSnapshot& snapshot, Span<const StringView> codeKeys,
                                Array<uint8>& out) noexcept {
    return WriteCatalogBinaryWith(snapshot, &codeKeys, out);
}

Result<CatalogSnapshot> CatalogSnapshot::FromBinary(Span<const uint8> bytes, uint64 revision,
                                                    CatalogLimits limits) noexcept {
    if (revision == 0) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::InvalidArgument);
    }

    auto parsed = ParseCatalogBinary(bytes, limits);
    if (!parsed) {
        return Result<CatalogSnapshot>::Failure(parsed.Error());
    }

    // 검사를 마친 값을 크기를 알고 한 번에 잡은 배열에 채운다. 키 표는 snapshot에 올리지 않는다
    // (등록부 채우기 — SetCodeTextRegistryFromCatalog).
    const CatalogBinaryLayout& layout = parsed.Value();
    auto allocated = Allocate(layout.culture, revision);
    if (!allocated) {
        return allocated;
    }

    CatalogSnapshot owned = Move(allocated.Value());
    detail::CatalogData& data = *owned.data_;
    auto idsReserved = data.ids.TryReserve(layout.count);
    if (!idsReserved) {
        return Result<CatalogSnapshot>::Failure(idsReserved.Error());
    }

    auto slotsReserved = data.slots.TryReserve(layout.count);
    if (!slotsReserved) {
        return Result<CatalogSnapshot>::Failure(slotsReserved.Error());
    }

    ByteReader idFill = layout.ids;
    ByteReader slotFill = layout.slots;
    for (uint32 index = 0; index < layout.count; ++index) {
        TextId id;
        id.high = idFill.ReadU64LE();
        id.low = idFill.ReadU64LE();
        detail::CatalogSlot slot;
        slot.sourceRevision = slotFill.ReadU64LE();
        slot.offset = slotFill.ReadU32LE();
        slot.length = slotFill.ReadU32LE();
        auto idAdded = data.ids.TryPushBack(id);
        if (!idAdded) {
            return Result<CatalogSnapshot>::Failure(idAdded.Error());
        }

        auto slotAdded = data.slots.TryPushBack(slot);
        if (!slotAdded) {
            return Result<CatalogSnapshot>::Failure(slotAdded.Error());
        }
    }

    // 번역 묶음을 한 번 복사한다. TryAssign이 UTF-8을 다시 검사한다(칸마다 검사와 두 번 —
    // 7.6절, 느리면 검사 없는 내부 assign을 더한다).
    auto copied = data.translations.TryAssign(CatalogBinaryText(layout.translations));
    if (!copied) {
        return Result<CatalogSnapshot>::Failure(copied.Error());
    }

    return Result<CatalogSnapshot>::Success(Move(owned));
}

Result<void> SetCodeTextRegistryFromCatalog(Span<const uint8> bytes, StringView sourceCulture,
                                            CatalogLimits limits) noexcept {
    if (!CatalogBinaryCultureCanonical(sourceCulture)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto parsed = ParseCatalogBinary(bytes, limits);
    if (!parsed) {
        return Result<void>::Failure(parsed.Error());
    }

    const CatalogBinaryLayout& layout = parsed.Value();
    if (layout.culture != sourceCulture) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!layout.hasKeys) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 코드 문구 수를 세어 임시 항목 배열을 한 번에 잡는다.
    usize codeTexts = 0;
    ByteReader keyCount = layout.keySlots;
    for (uint32 index = 0; index < layout.count; ++index) {
        keyCount.Skip(sizeof(uint32)); // 키 오프셋
        if (keyCount.ReadU32LE() != 0) {
            ++codeTexts;
        }
    }

    Array<CodeTextSource> entries(detail::DefaultTextAllocator());
    if (!entries.TryReserve(codeTexts)) {
        platform::Fatal("Out of memory in the code text registry");
    }

    ByteReader slotRead = layout.slots;
    ByteReader keySlotRead = layout.keySlots;
    for (uint32 index = 0; index < layout.count; ++index) {
        slotRead.Skip(sizeof(uint64)); // sourceRevision(검사에서 원문과 맞춰 봤다)
        const uint32 offset = slotRead.ReadU32LE();
        const uint32 length = slotRead.ReadU32LE();
        const uint32 keyOffset = keySlotRead.ReadU32LE();
        const uint32 keyLength = keySlotRead.ReadU32LE();
        if (keyLength == 0) {
            continue;
        }

        CodeTextSource entry;
        entry.key = CatalogBinaryText(layout.keys.Slice(keyOffset, keyLength));
        entry.source = CatalogBinaryText(layout.translations.Slice(offset, length));
        if (!entries.TryPushBack(entry)) {
            platform::Fatal("Out of memory in the code text registry");
        }
    }

    return SetCodeTextRegistry(Span<const CodeTextSource>(entries.View()));
}

} // namespace rocks
