// 굽기 키 시험(Docs/Design/Ignis 14.6.2절): 입력 byte 배치(domain·Guid LE·경로 길이 LE·경로)를
// 시험 안에서 직접 이어 만든 해시와 같음, 같은 입력은 같은 키, 입력 한 칸만 달라도 다른 키, 정렬
// 순서.
#include <ContentHashing/ContentHasher.h>
#include <StaticLighting/LightBakeKey.h>
#include <TestSupport/Test.h>

namespace rocks::test::light_bake_key_tests_file {

namespace {

// 시험 Entity Guid다.
constexpr Guid KeyTestEntity = {0x0123456789abcdefull, 0xfedcba9876543210ull};

// 기대 키를 14.6.2절 규칙대로 직접 만든다(byte 배열을 손으로 잇는다).
LightBakeKey ExpectedKey(const Guid& entity, StringView path) noexcept {
    uint8 bytes[256] = {};
    usize size = 0;
    const char domain[] = "Rocks.LightBakeKey.1";
    for (usize index = 0; index + 1 < sizeof(domain); ++index) {
        bytes[size++] = static_cast<uint8>(domain[index]);
    }

    for (uint32 index = 0; index < 8; ++index) {
        bytes[size++] = static_cast<uint8>(entity.high >> (index * 8));
    }

    for (uint32 index = 0; index < 8; ++index) {
        bytes[size++] = static_cast<uint8>(entity.low >> (index * 8));
    }

    const uint32 length = static_cast<uint32>(path.ByteCount());
    for (uint32 index = 0; index < 4; ++index) {
        bytes[size++] = static_cast<uint8>(length >> (index * 8));
    }

    for (usize index = 0; index < path.ByteCount(); ++index) {
        bytes[size++] = static_cast<uint8>(path.Data()[index]);
    }

    const ContentHash digest = ContentHasher::Hash(Span<const uint8>(bytes, size));
    LightBakeKey key;
    for (uint32 index = 0; index < 8; ++index) {
        key.high = (key.high << 8) | digest.bytes[index];
        key.low = (key.low << 8) | digest.bytes[8 + index];
    }

    return key;
}

LightBakeKey KeyOf(uint64 high, uint64 low) noexcept {
    LightBakeKey key;
    key.high = high;
    key.low = low;
    return key;
}

} // namespace

TEST(StaticLighting_LightBakeKeyFollowsByteLayout) {
    CHECK(MakeLightBakeKey(KeyTestEntity, "Mesh") == ExpectedKey(KeyTestEntity, "Mesh"));
    CHECK(MakeLightBakeKey(KeyTestEntity, "") == ExpectedKey(KeyTestEntity, ""));
    CHECK(MakeLightBakeKey(KeyTestEntity, "Root.Child.Light") ==
          ExpectedKey(KeyTestEntity, "Root.Child.Light"));
    CHECK(MakeLightBakeKey(Guid{}, "") == ExpectedKey(Guid{}, ""));
}

// 키는 에셋에 영구 저장되므로 값 자체를 고정한다(엔진 해시 구현과 무관한 BLAKE3 구현 — Python
// blake3 — 으로 같은 byte에서 구한 값이다). 해시 알고리즘이 바뀌면 이 시험이 먼저 알린다.
TEST(StaticLighting_LightBakeKeyGolden) {
    CHECK(MakeLightBakeKey(KeyTestEntity, "Mesh") ==
          KeyOf(0x7eed12f728597ac5ull, 0x420e026f8251d6beull));
    CHECK(MakeLightBakeKey(KeyTestEntity, "") ==
          KeyOf(0x289539deaa7fb49full, 0xe6837fa066e7ad62ull));
}

TEST(StaticLighting_LightBakeKeyIsStableAndDistinct) {
    const LightBakeKey key = MakeLightBakeKey(KeyTestEntity, "Mesh");
    CHECK(!key.IsNull());
    CHECK(MakeLightBakeKey(KeyTestEntity, "Mesh") == key);
    // 경로·Guid의 한 칸만 달라도 다른 키다(Actor 자신과 컴포넌트, high·low 바뀜, 경로 끝 글자).
    CHECK(MakeLightBakeKey(KeyTestEntity, "") != key);
    CHECK(MakeLightBakeKey(KeyTestEntity, "Mesi") != key);
    CHECK(MakeLightBakeKey(Guid{KeyTestEntity.low, KeyTestEntity.high}, "Mesh") != key);
    CHECK(MakeLightBakeKey(Guid{KeyTestEntity.high, KeyTestEntity.low + 1}, "Mesh") != key);
    // 경로 길이 칸이 있어 Guid byte와 경로 byte의 경계가 섞이지 않는다.
    CHECK(MakeLightBakeKey(KeyTestEntity, "a.b") != MakeLightBakeKey(KeyTestEntity, "a.b."));
}

TEST(StaticLighting_LightBakeKeyOrder) {
    const LightBakeKey a = KeyOf(1, 5);
    const LightBakeKey b = KeyOf(1, 6);
    const LightBakeKey c = KeyOf(2, 0);
    CHECK(LightBakeKeyLess(a, b));
    CHECK(LightBakeKeyLess(b, c));
    CHECK(LightBakeKeyLess(a, c));
    CHECK(!LightBakeKeyLess(b, a));
    CHECK(!LightBakeKeyLess(a, a));
    CHECK(LightBakeKey{}.IsNull());
    CHECK(!a.IsNull());
}

} // namespace rocks::test::light_bake_key_tests_file
