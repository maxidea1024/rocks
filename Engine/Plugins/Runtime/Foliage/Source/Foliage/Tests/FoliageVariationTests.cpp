// 식생마다 정해진 수의 시험(Docs/Design/Foliage 8.5절): 고정한 값, 배율마다 남는 식생, 난수의 고름.
#include <Foliage/Cells/FoliageVariation.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_variation_tests_file {

// 쿠킹 결과에 저장하는 값이다. 바뀌면 쿠킹 형식의 판도 올려야 한다.
TEST(Foliage_VariationIsFixed) {
    constexpr AssetId Type{Guid{1, 2}};
    CHECK(FoliageVariation::Of(IntVec2(0, 0), Type, 1) == 0x0f60);
    CHECK(FoliageVariation::Of(IntVec2(0, 0), Type, 2) == 0x09a2);
    CHECK(FoliageVariation::Of(IntVec2(-1, 3), Type, 1) == 0x84a2);
    CHECK(FoliageVariation::Of(IntVec2(3, -1), Type, 1) == 0x099e);
    CHECK(FoliageVariation::Of(IntVec2(0, 0), AssetId{Guid{2, 1}}, 1) == 0x4c4d);
    CHECK(FoliageVariation::Random(0) == 9505325.0f / 16777216.0f);
    CHECK(FoliageVariation::Random(1) == 9918517.0f / 16777216.0f);
    CHECK(FoliageVariation::Random(0xffff) == 633523.0f / 16777216.0f);
}

TEST(Foliage_VariationKeepsMoreAsDensityGrows) {
    constexpr uint32 Values = 1u << 16;
    constexpr float Scales[] = {0.0f, 0.25f, 0.4f, 0.8f, 1.0f};
    constexpr uint32 KeptRanks[] = {0, 64, 103, 205, 256};
    for (usize scale = 0; scale < 5; ++scale) {
        uint32 kept = 0;
        bool isNested = true;
        double randoms = 0.0;
        for (uint32 value = 0; value < Values; ++value) {
            const uint16 variation = static_cast<uint16>(value);
            if (!FoliageVariation::IsKept(variation, Scales[scale])) {
                continue;
            }

            ++kept;
            randoms += FoliageVariation::Random(variation);
            isNested =
                isNested && (scale == 4 || FoliageVariation::IsKept(variation, Scales[scale + 1]));
        }

        CHECK(kept == KeptRanks[scale] * 256 && isNested);
        // 밀도를 줄여도 남는 것의 난수가 한쪽으로 몰리지 않는다.
        const double mean = kept != 0 ? randoms / kept : 0.5;
        CHECK(mean > 0.48 && mean < 0.52);
    }
}

} // namespace rocks::test::foliage_variation_tests_file
