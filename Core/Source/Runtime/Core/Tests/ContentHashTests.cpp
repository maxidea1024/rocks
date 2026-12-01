#include <Core/Hash/ContentHash.h>
#include <Core/Hash/TypeHash.h>
#include <TestSupport/Test.h>

// 콘텐츠 해시 값 타입 시험이다(Core/Hash/ContentHash.h — Docs/Design/ContentHash.ko.md CH2):
// 16진수 왕복(소문자 쓰기, 대소문자 무관 읽기)·길이·문자 오류, 같음 비교, SeededHash 특수화(32 byte
// 모두가 키다).
using namespace rocks;

namespace content_hash_tests_file {

// 32 byte가 0x00, 0x11, ..., 0xff, 0x00, ...인 값과 그 16진수다.
constexpr const char* PatternHex =
    "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
constexpr const char* PatternUpperHex =
    "00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF";

ContentHash Pattern() noexcept {
    ContentHash hash;
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        hash.bytes[index] = static_cast<uint8>((index % 16) * 0x11);
    }

    return hash;
}

TEST(ContentHash_HexRoundTripAndRejectsInvalidText) {
    const ContentHash hash = Pattern();
    char hex[ContentHash::HexBytes + 1];
    hash.ToHex(hex);
    CHECK(StringView(hex) == StringView(PatternHex));

    auto parsed = ContentHash::ParseHex(StringView(hex, ContentHash::HexBytes));
    REQUIRE(parsed);
    CHECK(parsed.Value() == hash);
    auto upper = ContentHash::ParseHex(PatternUpperHex);
    REQUIRE(upper);
    CHECK(upper.Value() == hash);

    CHECK(ContentHash::ParseHex("").Error() == ErrorCode::InvalidArgument);
    CHECK(ContentHash::ParseHex(StringView(PatternHex, ContentHash::HexBytes - 1)).Error() ==
          ErrorCode::InvalidArgument);
    char bad[ContentHash::HexBytes + 1];
    hash.ToHex(bad);
    bad[ContentHash::HexBytes - 1] = 'g';
    CHECK(ContentHash::ParseHex(StringView(bad, ContentHash::HexBytes)).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(ContentHash_EqualityAndSeededHashUseAllBytes) {
    const HashSeed seed{0x0706050403020100ull, 0x0f0e0d0c0b0a0908ull};
    const ContentHash hash = Pattern();
    ContentHash same = hash;
    CHECK(same == hash);
    CHECK(SeededHash<ContentHash>(seed)(hash) == SeededHash<ContentHash>(seed)(same));
    for (usize index = 0; index < ContentHash::Bytes; index += ContentHash::Bytes - 1) {
        ContentHash other = hash;
        other.bytes[index] = static_cast<uint8>(other.bytes[index] ^ 1u);
        CHECK(!(other == hash));
        CHECK(SeededHash<ContentHash>(seed)(other) != SeededHash<ContentHash>(seed)(hash));
    }

    CHECK(SeededHash<ContentHash>(seed)(hash) != SeededHash<ContentHash>(HashSeed{1, 2})(hash));
}

} // namespace content_hash_tests_file
