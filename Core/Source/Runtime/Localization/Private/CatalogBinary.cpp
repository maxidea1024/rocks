#include "LocalizationInternal.h"
#include <ContentHashing/Blake3Hasher.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Localization/CatalogBinary.h>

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

StringView CatalogBinaryText(Span<const uint8> bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

Result<CatalogSnapshot> CatalogBinaryCorrupt() noexcept {
    return Result<CatalogSnapshot>::Failure(ErrorCode::CorruptData);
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

} // namespace

Result<void> WriteCatalogBinary(const CatalogSnapshot& snapshot, Array<uint8>& out) noexcept {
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

    // Create·FromBinary 한도(항목 1M, byte 256 MiB)라 모든 수가 uint32에 들고 합이 넘치지 않는다.
    static_assert(MaxCatalogEntries <= NumericLimits<uint32>::Max());
    static_assert(MaxCatalogBytes <= NumericLimits<uint32>::Max());
    const usize count = data->ids.Size();
    const usize cultureBytes = data->culture.ByteCount();
    const usize translationBytes = data->translations.ByteCount();
    const usize total = CatalogBinaryHeaderBytes + cultureBytes +
                        count * (CatalogBinaryIdBytes + CatalogBinarySlotBytes) + translationBytes;
    auto reserved = out.TryReserve(total);
    if (!reserved) {
        return reserved;
    }

    const uint8 emptyHash[ContentHash::Bytes] = {};
    ByteWriter writer(out);
    writer.WriteBytes(Span<const uint8>(CatalogBinaryMagic));
    writer.WriteU32LE(CatalogBinaryVersion);
    writer.WriteU32LE(0);
    writer.WriteU32LE(static_cast<uint32>(count));
    writer.WriteU32LE(static_cast<uint32>(cultureBytes));
    writer.WriteU32LE(static_cast<uint32>(translationBytes));
    writer.WriteU32LE(0);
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

    writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(data->translations.Data()),
                                        translationBytes));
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

Result<CatalogSnapshot> CatalogSnapshot::FromBinary(Span<const uint8> bytes, uint64 revision,
                                                    CatalogLimits limits) noexcept {
    if (revision == 0 || limits.maxEntries > MaxCatalogEntries ||
        limits.maxTotalBytes > MaxCatalogBytes) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::InvalidArgument);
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
        return Result<CatalogSnapshot>::Failure(ErrorCode::Unsupported);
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

    // 키 묶음도 메모리 한도에 든다(LZ5b1b가 등록부에 올린다).
    if (count > limits.maxEntries ||
        uint64{cultureBytes} + translationBytes + keyBytes > limits.maxTotalBytes) {
        return Result<CatalogSnapshot>::Failure(ErrorCode::CapacityExceeded);
    }

    const ContentHash hash = CatalogBinaryHash(bytes);
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        if (storedHash[index] != hash.bytes[index]) {
            return CatalogBinaryCorrupt();
        }
    }

    ByteReader sections(bytes.Mid(CatalogBinaryHeaderBytes));
    const StringView culture = CatalogBinaryText(sections.Take(cultureBytes));
    const ByteReader ids = sections.Sub(count * CatalogBinaryIdBytes);
    const ByteReader slots = sections.Sub(count * CatalogBinarySlotBytes);
    ByteReader keySlots = sections.Sub(keySlotBytes);
    const Span<const uint8> translations = sections.Take(translationBytes);
    const Span<const uint8> keys = sections.Take(keyBytes);
    if (sections.Failed() || !sections.AtEnd()) {
        platform::Fatal("Catalog binary sections do not match the checked size");
    }

    if (culture.IsEmpty() || !culture.ValidateUtf8() || !CatalogBinaryCultureCanonical(culture)) {
        return CatalogBinaryCorrupt();
    }

    // 키 칸은 snapshot에 올리지 않고 검사만 한다(LZ5b1b가 따로 읽는다).
    const uint32 keySlotCount = hasKeys ? count : 0;
    uint64 keyEnd = 0;
    for (uint32 index = 0; index < keySlotCount; ++index) {
        const uint32 offset = keySlots.ReadU32LE();
        const uint32 length = keySlots.ReadU32LE();
        if (!CatalogBinarySlotValid(offset, length, keys, keyEnd)) {
            return CatalogBinaryCorrupt();
        }
    }

    if (keyEnd != keyBytes) {
        return CatalogBinaryCorrupt();
    }

    // 1차: 할당 없이 id·칸을 모두 검사한다(손상 파일의 오류가 allocator 상태와 상관없이
    // CorruptData다 — Create도 할당 전에 오류를 정한다).
    {
        ByteReader idCheck = ids;
        ByteReader slotCheck = slots;
        TextId previous;
        uint64 translationEnd = 0;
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
                !CatalogBinarySlotValid(offset, length, translations, translationEnd)) {
                return CatalogBinaryCorrupt();
            }
        }

        if (translationEnd != translationBytes) {
            return CatalogBinaryCorrupt();
        }
    }

    // 2차: 검사를 마친 값을 크기를 알고 한 번에 잡은 배열에 채운다.
    auto allocated = Allocate(culture, revision);
    if (!allocated) {
        return allocated;
    }

    CatalogSnapshot owned = Move(allocated.Value());
    detail::CatalogData& data = *owned.data_;
    auto idsReserved = data.ids.TryReserve(count);
    if (!idsReserved) {
        return Result<CatalogSnapshot>::Failure(idsReserved.Error());
    }

    auto slotsReserved = data.slots.TryReserve(count);
    if (!slotsReserved) {
        return Result<CatalogSnapshot>::Failure(slotsReserved.Error());
    }

    ByteReader idFill = ids;
    ByteReader slotFill = slots;
    for (uint32 index = 0; index < count; ++index) {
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
    auto copied = data.translations.TryAssign(CatalogBinaryText(translations));
    if (!copied) {
        return Result<CatalogSnapshot>::Failure(copied.Error());
    }

    return Result<CatalogSnapshot>::Success(Move(owned));
}

} // namespace rocks
