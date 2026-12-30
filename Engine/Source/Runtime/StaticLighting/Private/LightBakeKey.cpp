// 굽기 키 해시(Docs/Design/Ignis 14.6.2절).
#include <ContentHashing/ContentHasher.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

namespace {

// 키 해시 입력의 domain 문자열이다(형식을 바꾸면 끝 번호를 올린다).
constexpr char LightBakeKeyDomain[] = "Rocks.LightBakeKey.1";

// uint64·uint32 하나의 byte 수다.
constexpr usize LightBakeKeyWordBytes = 8;
constexpr usize LightBakeKeyCountBytes = 4;

// byte 하나의 bit 수다.
constexpr uint32 LightBakeKeyByteBits = 8;

void LightBakeKeyPutLittleEndian(ContentHasher& hasher, uint64 value, usize bytes) noexcept {
    uint8 buffer[LightBakeKeyWordBytes] = {};
    for (usize index = 0; index < bytes; ++index) {
        buffer[index] = static_cast<uint8>(value >> (index * LightBakeKeyByteBits));
    }

    hasher.Update(Span<const uint8>(buffer, bytes));
}

uint64 LightBakeKeyReadBigEndian(const uint8* bytes) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < LightBakeKeyWordBytes; ++index) {
        value = (value << LightBakeKeyByteBits) | bytes[index];
    }

    return value;
}

} // namespace

LightBakeKey MakeLightBakeKey(const Guid& entity, StringView componentPath) noexcept {
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(LightBakeKeyDomain),
                                    sizeof(LightBakeKeyDomain) - 1));
    LightBakeKeyPutLittleEndian(hasher, entity.high, LightBakeKeyWordBytes);
    LightBakeKeyPutLittleEndian(hasher, entity.low, LightBakeKeyWordBytes);
    LightBakeKeyPutLittleEndian(hasher, static_cast<uint32>(componentPath.ByteCount()),
                                LightBakeKeyCountBytes);
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(componentPath.Data()),
                                    componentPath.ByteCount()));
    const ContentHash digest = hasher.Finish();

    LightBakeKey key;
    key.high = LightBakeKeyReadBigEndian(digest.bytes);
    key.low = LightBakeKeyReadBigEndian(digest.bytes + LightBakeKeyWordBytes);
    return key;
}

} // namespace rocks
