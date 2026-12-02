#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>

namespace rocks {

namespace {

// 해시 입력의 길이 접두 byte 수다(u32 little-endian).
constexpr usize LengthPrefixBytes = 4;
// Guid 한 쪽(high·low)의 byte 수다.
constexpr usize GuidHalfBytes = 8;
constexpr uint32 BitsPerByte = 8;

void UpdateWithLength(ContentHasher& hasher, Span<const uint8> data) noexcept {
    const uint64 length = data.Size();
    uint8 prefix[LengthPrefixBytes] = {};
    for (usize index = 0; index < LengthPrefixBytes; ++index) {
        prefix[index] = static_cast<uint8>((length >> (index * BitsPerByte)) & 0xFFu);
    }

    hasher.Update(Span<const uint8>(prefix, LengthPrefixBytes));
    hasher.Update(data);
}

void WriteBigEndian(uint64 value, uint8* out) noexcept {
    for (usize index = 0; index < GuidHalfBytes; ++index) {
        out[index] =
            static_cast<uint8>((value >> ((GuidHalfBytes - 1 - index) * BitsPerByte)) & 0xFFu);
    }
}

uint64 ReadBigEndian(const uint8* in) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < GuidHalfBytes; ++index) {
        value = (value << BitsPerByte) | in[index];
    }

    return value;
}

} // namespace

GuidByteArray GuidBytes(const Guid& value) noexcept {
    GuidByteArray out;
    WriteBigEndian(value.high, out.bytes);
    WriteBigEndian(value.low, out.bytes + GuidHalfBytes);
    return out;
}

Guid DeriveGuid(StringView domain, Span<const Span<const uint8>> parts) noexcept {
    ContentHasher hasher;
    UpdateWithLength(hasher, Span<const uint8>(reinterpret_cast<const uint8*>(domain.Data()),
                                               domain.ByteCount()));
    for (const Span<const uint8>& part : parts) {
        UpdateWithLength(hasher, part);
    }

    const ContentHash hash = hasher.Finish();
    Guid out;
    out.high = ReadBigEndian(hash.bytes);
    out.low = ReadBigEndian(hash.bytes + GuidHalfBytes);
    return out;
}

Guid DeriveGuid(StringView domain, const Guid& first, const Guid& second) noexcept {
    const GuidByteArray a = GuidBytes(first);
    const GuidByteArray b = GuidBytes(second);
    const Span<const uint8> parts[] = {a.View(), b.View()};
    return DeriveGuid(domain, Span<const Span<const uint8>>(parts, 2));
}

} // namespace rocks
