// 굽기 키 해시(Docs/Design/Ignis 14.6.2절).
#include <ContentHashing/ContentHasher.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks {

namespace {

// 키 해시 입력의 domain 문자열이다(형식을 바꾸면 끝 번호를 올린다).
constexpr char LightBakeKeyDomain[] = "Rocks.LightBakeKey.1";
constexpr char LightBakeInstancesKeyDomain[] = "Rocks.LightBakeKey.Instances.1";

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

void LightBakeKeyPutText(ContentHasher& hasher, StringView text) noexcept {
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
}

void LightBakeKeyPutGuid(ContentHasher& hasher, const Guid& value) noexcept {
    LightBakeKeyPutLittleEndian(hasher, value.high, LightBakeKeyWordBytes);
    LightBakeKeyPutLittleEndian(hasher, value.low, LightBakeKeyWordBytes);
}

// 두 키가 함께 쓰는 앞부분이다.
void LightBakeKeyPutComponent(ContentHasher& hasher, StringView domain, const Guid& entity,
                              StringView componentPath) noexcept {
    LightBakeKeyPutText(hasher, domain);
    LightBakeKeyPutGuid(hasher, entity);
    LightBakeKeyPutLittleEndian(hasher, static_cast<uint32>(componentPath.ByteCount()),
                                LightBakeKeyCountBytes);
    LightBakeKeyPutText(hasher, componentPath);
}

LightBakeKey LightBakeKeyFinish(ContentHasher& hasher) noexcept {
    const ContentHash digest = hasher.Finish();

    LightBakeKey key;
    key.high = LightBakeKeyReadBigEndian(digest.bytes);
    key.low = LightBakeKeyReadBigEndian(digest.bytes + LightBakeKeyWordBytes);
    return key;
}

} // namespace

LightBakeKey MakeLightBakeKey(const Guid& entity, StringView componentPath) noexcept {
    ContentHasher hasher;
    LightBakeKeyPutComponent(hasher, LightBakeKeyDomain, entity, componentPath);
    return LightBakeKeyFinish(hasher);
}

LightBakeKey MakeLightBakeKey(const Guid& entity, StringView componentPath,
                              const LightBakeInstanceGroup& group) noexcept {
    ContentHasher hasher;
    LightBakeKeyPutComponent(hasher, LightBakeInstancesKeyDomain, entity, componentPath);
    LightBakeKeyPutGuid(hasher, group.asset);
    LightBakeKeyPutLittleEndian(hasher, group.part, LightBakeKeyCountBytes);
    LightBakeKeyPutLittleEndian(hasher, group.partInstance, LightBakeKeyCountBytes);
    LightBakeKeyPutLittleEndian(hasher, group.duplicate, LightBakeKeyCountBytes);
    return LightBakeKeyFinish(hasher);
}

} // namespace rocks
