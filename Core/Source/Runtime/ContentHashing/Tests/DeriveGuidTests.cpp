#include <ContentHashing/DeriveGuid.h>
#include <TestSupport/Test.h>

// 결정적 Guid 결합 함수 시험이다(Docs/Design/WorldEditing.ko.md WE-D14):
// - 고정 기준값(Python blake3로 같은 형식을 계산한 값 — 형식이 바뀌면 깨진다).
// - 같은 입력은 같은 값, 도메인·입력 순서·입력 경계가 다르면 다른 값.
// - Guid 둘 결합은 GuidBytes 두 조각과 같다.
using namespace rocks;

namespace derive_guid_tests_file {

constexpr Guid PairFirst{0x0123456789ABCDEFull, 0xFEDCBA9876543210ull};
constexpr Guid PairSecond{1, 2};
constexpr StringView PairDomain = "Rocks.Test.Pair.v1";
// blake3([u32 le 도메인 길이][도메인][u32 le 16][first BE][u32 le 16][second BE])의 앞 16 byte다.
constexpr Guid PairExpected{0x2709ad1e768cadb2ull, 0xafe8307ba4ccb64aull};
// 빈 도메인·입력 없음: blake3([u32 le 0])의 앞 16 byte다.
constexpr Guid EmptyExpected{0xec2bd03bf86b935full, 0xa34d71ad7ebb049full};

TEST(DeriveGuid_MatchesReferenceValues) {
    CHECK(DeriveGuid(PairDomain, PairFirst, PairSecond) == PairExpected);
    CHECK(DeriveGuid("", Span<const Span<const uint8>>()) == EmptyExpected);
}

TEST(DeriveGuid_GuidBytesAreBigEndianHighThenLow) {
    const GuidByteArray bytes = GuidBytes(PairFirst);
    CHECK(bytes.bytes[0] == 0x01 && bytes.bytes[7] == 0xEF);
    CHECK(bytes.bytes[8] == 0xFE && bytes.bytes[15] == 0x10);
}

TEST(DeriveGuid_PairEqualsTwoParts) {
    const GuidByteArray a = GuidBytes(PairFirst);
    const GuidByteArray b = GuidBytes(PairSecond);
    const Span<const uint8> parts[] = {a.View(), b.View()};
    CHECK(DeriveGuid(PairDomain, Span<const Span<const uint8>>(parts, 2)) ==
          DeriveGuid(PairDomain, PairFirst, PairSecond));
}

TEST(DeriveGuid_DomainOrderAndBoundariesMatter) {
    const Guid base = DeriveGuid(PairDomain, PairFirst, PairSecond);
    CHECK(DeriveGuid(PairDomain, PairFirst, PairSecond) == base);
    CHECK(!(DeriveGuid("Rocks.Test.Other.v1", PairFirst, PairSecond) == base));
    CHECK(!(DeriveGuid(PairDomain, PairSecond, PairFirst) == base));

    // 같은 byte열을 경계만 옮겨 나눈 두 조합은 길이 접두 때문에 다르다.
    const uint8 bytes[] = {1, 2, 3, 4};
    const Span<const uint8> split13[] = {Span<const uint8>(bytes, 1),
                                         Span<const uint8>(bytes + 1, 3)};
    const Span<const uint8> split31[] = {Span<const uint8>(bytes, 3),
                                         Span<const uint8>(bytes + 3, 1)};
    CHECK(!(DeriveGuid(PairDomain, Span<const Span<const uint8>>(split13, 2)) ==
            DeriveGuid(PairDomain, Span<const Span<const uint8>>(split31, 2))));

    // 도메인과 첫 입력의 경계도 옮겨지지 않는다.
    const uint8 tail[] = {'X'};
    const Span<const uint8> one[] = {Span<const uint8>(tail, 1)};
    CHECK(!(DeriveGuid("AX", Span<const Span<const uint8>>()) ==
            DeriveGuid("A", Span<const Span<const uint8>>(one, 1))));
}

} // namespace derive_guid_tests_file
