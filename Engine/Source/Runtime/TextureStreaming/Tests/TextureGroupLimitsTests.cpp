#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <TestSupport/Test.h>
#include <TextureStreaming/TextureGroupLimits.h>

// 그룹의 등급별 최대 크기를 mip 수로 바꾸는 규칙의 시험이다
// (Docs/Design/TextureStreaming 5.10.2절).
using namespace rocks;
using namespace rocks::streaming;

namespace texture_group_limits_tests_file {

constexpr TextureGroupLimits Sized{.qualitySizes = {256, 512, 1024, 2048},
                                   .smallerSize = 1024,
                                   .smallestSize = 512,
                                   .smallerBias = 1,
                                   .smallestBias = 2};

uint32 MaxMipsOf(const TextureGroupLimits& limits, const TextureGroupLevels& levels) noexcept {
    return SelectTextureMipLimit(limits, levels).maxMips;
}

TEST(TextureStreaming_GroupLimitsDefaultToNothing) {
    CHECK(SelectTextureMipLimit(Sized, {}) == TextureMipLimit{});
    for (const int32 quality : {0, 1, 2, 3}) {
        for (const uint32 tier : {0u, 1u, 2u}) {
            const TextureGroupLevels levels{
                .quality = quality, .maxQuality = quality, .memoryTier = tier};
            CHECK(SelectTextureMipLimit({}, levels) == TextureMipLimit{});
        }
    }
}

// 품질 등급은 상한을 넘지 못한다. 품질 등급이 없으면 상한의 크기를 쓴다.
TEST(TextureStreaming_GroupLimitsFollowTheQuality) {
    // 256 texel이면 mip 9개다.
    for (const int32 quality : {0, 1, 2, 3}) {
        CHECK(MaxMipsOf(Sized, {.quality = quality}) == 9u + static_cast<uint32>(quality));
        CHECK(MaxMipsOf(Sized, {.maxQuality = quality}) == 9u + static_cast<uint32>(quality));
    }

    CHECK(MaxMipsOf(Sized, {.quality = 3, .maxQuality = 1}) == 10);
    CHECK(MaxMipsOf(Sized, {.quality = 0, .maxQuality = 2}) == 9);
    CHECK(SelectTextureMipLimit(Sized, {.quality = 0}).mipBias == 0);
}

// 메모리 등급과 품질 등급 가운데 작은 쪽이 상한이다.
TEST(TextureStreaming_GroupLimitsUseTheSmallerSize) {
    CHECK((SelectTextureMipLimit(Sized, {.memoryTier = 1}) ==
           TextureMipLimit{.maxMips = 11, .mipBias = 1}));
    CHECK((SelectTextureMipLimit(Sized, {.memoryTier = 2}) ==
           TextureMipLimit{.maxMips = 10, .mipBias = 2}));
    CHECK(MaxMipsOf(Sized, {.quality = 3, .memoryTier = 2}) == 10);
    CHECK(MaxMipsOf(Sized, {.quality = 0, .memoryTier = 2}) == 9);
    // 품질 등급에만 크기가 있으면 메모리 등급이 그것을 풀지 않는다.
    TextureGroupLimits quality = Sized;
    quality.smallestSize = 0;
    CHECK(MaxMipsOf(quality, {.quality = 1, .memoryTier = 2}) == 10);
}

// 2의 거듭제곱이 아닌 크기는 올림한다. 아주 큰 값도 받는다.
TEST(TextureStreaming_GroupLimitsRoundSizesUp) {
    const auto mips = [](uint32 size) noexcept {
        return MaxMipsOf({.smallerSize = size}, {.memoryTier = 1});
    };
    CHECK(mips(1) == 1 && mips(2) == 2 && mips(3) == 3 && mips(4) == 3);
    CHECK(mips(512) == 10 && mips(513) == 11 && mips(1000) == 11 && mips(1024) == 11);
    CHECK(mips(NumericLimits<uint32>::Max()) == 33);
}

TEST(TextureStreaming_MipLimitApplies) {
    CHECK(TextureMipLimit{}.Apply(11, 5) == 11);
    CHECK((TextureMipLimit{.maxMips = 8}.Apply(11, 5) == 8));
    CHECK((TextureMipLimit{.maxMips = 12}.Apply(11, 5) == 11));
    CHECK((TextureMipLimit{.maxMips = 3}.Apply(11, 5) == 5));
    CHECK((TextureMipLimit{.mipBias = 2}.Apply(11, 5) == 9));
    CHECK((TextureMipLimit{.mipBias = 11}.Apply(11, 1) == 1));
    CHECK((TextureMipLimit{.mipBias = NumericLimits<uint32>::Max()}.Apply(11, 5) == 5));
    // 먼저 뺀 것은 상한에 이미 들어 있어 두 번 깎이지 않는다.
    CHECK((TextureMipLimit{.maxMips = 9, .mipBias = 2}.Apply(11, 5) == 9));
    CHECK((TextureMipLimit{.maxMips = 9, .mipBias = 3}.Apply(11, 5) == 8));
}

TEST(TextureStreaming_GroupLevelsAreChecked) {
    CHECK(AreTextureGroupLevelsValid({}));
    CHECK(AreTextureGroupLevelsValid({.quality = 3, .maxQuality = 3, .memoryTier = 2}));
    for (const int32 quality : {-2, 4}) {
        CHECK(!AreTextureGroupLevelsValid({.quality = quality}));
        CHECK(!AreTextureGroupLevelsValid({.maxQuality = quality}));
    }

    CHECK(!AreTextureGroupLevelsValid({.memoryTier = 3}));
}

} // namespace texture_group_limits_tests_file
