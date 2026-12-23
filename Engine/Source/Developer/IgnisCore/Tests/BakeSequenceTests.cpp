// 굽기 표본열 시험(Docs/Design/Ignis 14.10.5·14.10.13절): 따로 짠 생성기의 golden 요약과 같고,
// 정점· 차원마다 이어진 2^k개가 2^k칸을 하나씩 채우며, 값이 1보다 작고, seed가 모든 칸에 따라
// 달라진다.
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <TestSupport/Test.h>

namespace rocks::ignis::test::bake_sequence_tests_file {

namespace {

constexpr uint32 UnitBits = 24;
constexpr float UnitScale = 16777216.0f;

// 표본 값은 2^-24의 배수이므로 정수로 되돌려도 잃는 것이 없다.
uint32 ToInteger(float value) {
    return static_cast<uint32>(value * UnitScale);
}

void ReadComponents(const BakeSample4& sample, uint32 (&out)[4]) {
    out[0] = ToInteger(sample.x);
    out[1] = ToInteger(sample.y);
    out[2] = ToInteger(sample.z);
    out[3] = ToInteger(sample.w);
}

// FNV-1a를 32 bit 단어 단위로 돌린 요약이다. golden은 엔진 코드와 따로 쓴 계산(14.10.5절 정의)에서
// 얻었다.
uint64 DigestOfSequence(uint32 seed) {
    constexpr uint64 Offset = 0xcbf29ce484222325ull;
    constexpr uint64 Prime = 0x100000001b3ull;
    constexpr uint32 SampleCount = 1024;
    uint64 digest = Offset;
    for (uint32 index = 0; index < SampleCount; ++index) {
        BakeSequence sequence(seed, index);
        for (uint32 call = 0; call < 2; ++call) {
            uint32 components[4];
            ReadComponents(sequence.Next4D(), components);
            for (const uint32 component : components) {
                digest = (digest ^ component) * Prime;
            }
        }
    }

    return digest;
}

} // namespace

TEST(BakeSequence_MatchesGolden) {
    CHECK(DigestOfSequence(0) == 0x9e626ac98c3aeaeaull);
    CHECK(DigestOfSequence(1) == 0x2f46415a559f1c77ull);
    CHECK(DigestOfSequence(0x12345678u) == 0x94d206b893258f02ull);
}

// 이어진 2^k개 번호의 묶음은 어느 정점·차원에서도 2^k칸을 하나씩 채운다.
TEST(BakeSequence_EveryBlockIsStratified) {
    constexpr uint32 TotalCount = 512;
    const uint32 blockBits[] = {1, 3, 6, 8};
    for (uint32 call = 0; call < 3; ++call) {
        for (const uint32 bits : blockBits) {
            const uint32 blockSize = 1u << bits;
            for (uint32 start = 0; start < TotalCount; start += blockSize) {
                bool seen[4][256] = {};
                bool repeated = false;
                for (uint32 index = start; index < start + blockSize; ++index) {
                    BakeSequence sequence(0x5a3d550du, index);
                    BakeSample4 sample;
                    for (uint32 step = 0; step <= call; ++step) {
                        sample = sequence.Next4D();
                    }

                    uint32 components[4];
                    ReadComponents(sample, components);
                    for (uint32 dimension = 0; dimension < 4; ++dimension) {
                        const uint32 cell = components[dimension] >> (UnitBits - bits);
                        repeated = repeated || seen[dimension][cell];
                        seen[dimension][cell] = true;
                    }
                }

                CHECK(!repeated);
            }
        }
    }
}

TEST(BakeSequence_ValuesStayBelowOne) {
    CHECK(bake_sequence::ToUnitFloat(NumericLimits<uint32>::Max()) < 1.0f);
    CHECK(bake_sequence::ToUnitFloat(0u) == 0.0f);
    CHECK(bake_sequence::ToUnitFloat(0x80000000u) == 0.5f);
}

TEST(BakeSequence_SeedDependsOnEveryField) {
    LightBakeKey key;
    key.low = 0x1122334455667788ull;
    key.high = 0x99aabbccddeeff00ull;
    const uint32 base = BakeTexelSeed(7, key, 3, 1, 77, 1);
    CHECK(base == 0x5a3d550du);

    LightBakeKey otherLow = key;
    otherLow.low ^= 1ull << 40;
    LightBakeKey otherHigh = key;
    otherHigh.high ^= 1;
    CHECK(BakeTexelSeed(8, key, 3, 1, 77, 1) != base);
    CHECK(BakeTexelSeed(7ull | (1ull << 32), key, 3, 1, 77, 1) != base);
    CHECK(BakeTexelSeed(7, otherLow, 3, 1, 77, 1) != base);
    CHECK(BakeTexelSeed(7, otherHigh, 3, 1, 77, 1) != base);
    CHECK(BakeTexelSeed(7, key, 2, 1, 77, 1) != base);
    CHECK(BakeTexelSeed(7, key, 3, 0, 77, 1) != base);
    CHECK(BakeTexelSeed(7, key, 3, 1, 78, 1) != base);
    CHECK(BakeTexelSeed(7, key, 3, 1, 77, 0) != base);
}

} // namespace rocks::ignis::test::bake_sequence_tests_file
