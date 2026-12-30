// 높이 병합 시험(Docs/Design/Terrain 12.1절 "병합 높이"·12.3절 UE 식 대조, 10.1절 TN1b).
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainHeightCodec.h>
#include <TerrainTools/Merge/TerrainAlphaCodec.h>
#include <TerrainTools/Merge/TerrainMerge.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_merge_height_tests_file {

namespace {

constexpr uint16 Mid = 32768;

// UE 식 참조 계산(최적화 없음, 줄마다 UE 근거).

// LandscapeCommon.ush:59 UnpackHeightAlpha — ExtractedAlpha = AlphaWithFlags >> 2,
// OutAlpha = ExtractedAlpha / ((1 << 14) − 1).
float ReferenceUnpackHeightAlpha(uint16 packed) {
    const uint32 extracted = static_cast<uint32>(packed) >> 2;
    return static_cast<float>(extracted) / static_cast<float>((1 << 14) - 1);
}

// LandscapeEditLayersHeightmaps.usf:60–65 ExtractAlpha — (AlphaWithFlags & 0xFFFC) / 65532.
float ReferenceExtractAlpha(uint16 packed) {
    const int32 alpha = static_cast<int32>(packed) & 0xFFFC;
    return static_cast<float>(alpha) / 65532.0f;
}

// HLSL round(Round_ne): 정확히 반이면 짝수 쪽. 정수 변환으로 따로 구현한다.
float ReferenceRound(float value) {
    const float truncated = static_cast<float>(static_cast<int64>(value));
    const float lower = value < truncated ? truncated - 1.0f : truncated;
    const float fraction = value - lower;
    if (fraction != 0.5f) {
        return fraction < 0.5f ? lower : lower + 1.0f;
    }

    return (static_cast<int64>(lower) % 2 == 0) ? lower : lower + 1.0f;
}

// LandscapeEditLayersHeightmaps.usf:99–158 MergeEditLayerPS(16 bit 값은 정수 그대로 — 11.2절).
uint16 ReferenceMergeTexel(uint16 previousTexel, uint16 currentTexel, uint16 alphaTexel, int mode,
                           float editLayerAlpha) {
    const float currentLayerHeight = static_cast<float>(currentTexel) - 32768.0f;    // :104
    const float previousLayersHeight = static_cast<float>(previousTexel) - 32768.0f; // :106
    float finalHeight = previousLayersHeight;                                        // :107
    if (mode == 0) {                                        // ADDITIVE :109
        finalHeight += editLayerAlpha * currentLayerHeight; // :111
    } else if (mode == 1) {                                 // LEGACYALPHABLEND :113
        const float layerHeightAlphaBlend = ReferenceExtractAlpha(alphaTexel); // :115
        const float newHeight =
            editLayerAlpha * currentLayerHeight + (layerHeightAlphaBlend * previousLayersHeight);
        const uint32 raiseLower = alphaTexel & 0xFFu; // :117 floor(a * 255 + 0.5) = 하위 byte
        const bool lowerTerrain = (raiseLower & 1u) != 0;
        const bool raiseTerrain = (raiseLower & 2u) != 0;
        if ((raiseTerrain && newHeight > previousLayersHeight) ||
            (lowerTerrain && newHeight < previousLayersHeight)) { // :120
            finalHeight = newHeight;
        } else {
            finalHeight = previousLayersHeight;
        }
    } else { // ALPHABLEND :129
        const float layerHeightAlphaBlend = ReferenceUnpackHeightAlpha(alphaTexel);
        const uint32 heightFlags = alphaTexel & 0x3u;
        const float finalAlpha = editLayerAlpha * layerHeightAlphaBlend; // :134
        if (heightFlags == 3u) {                                         // :135
            finalHeight =
                previousLayersHeight + finalAlpha * (currentLayerHeight - previousLayersHeight);
        } else if ((heightFlags & 1u) != 0) { // MIN :139
            const float target = previousLayersHeight < currentLayerHeight ? previousLayersHeight
                                                                           : currentLayerHeight;
            finalHeight = previousLayersHeight + finalAlpha * (target - previousLayersHeight);
        } else if ((heightFlags & 2u) != 0) { // MAX :143
            const float target = previousLayersHeight > currentLayerHeight ? previousLayersHeight
                                                                           : currentLayerHeight;
            finalHeight = previousLayersHeight + finalAlpha * (target - previousLayersHeight);
        } else if (heightFlags == 0u) { // ADDITIVE :148
            finalHeight += currentLayerHeight * finalAlpha;
        }
    }

    finalHeight += 32768.0f; // :154
    finalHeight =
        finalHeight < 0.0f ? 0.0f : (finalHeight > 65535.0f ? 65535.0f : finalHeight); // :155
    // LandscapeCommon.ush:28 PackHeight — (uint)clamp(round(InHeight), 0, 65535).
    float rounded = ReferenceRound(finalHeight);
    rounded = rounded < 0.0f ? 0.0f : (rounded > 65535.0f ? 65535.0f : rounded);
    return static_cast<uint16>(rounded);
}

// 도우미.

// 결정적 의사 난수(xorshift32)다.
struct MergeTestRandom {
    uint32 state = 0x9E3779B9u;

    uint32 Next() noexcept {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }
};

TerrainHeightBlendMode BlendModeOf(int mode) noexcept {
    return mode == 0 ? TerrainHeightBlendMode::Additive
                     : (mode == 1 ? TerrainHeightBlendMode::LegacyAlphaBlend
                                  : TerrainHeightBlendMode::AlphaBlend);
}

uint16 Relative(int32 delta) noexcept {
    return static_cast<uint16>(static_cast<int32>(Mid) + delta);
}

} // namespace

TEST(TerrainTools_AlphaCodec) {
    CHECK(TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAdditive) == 0xFFFC);
    CHECK(TerrainAlphaCodec::Pack(2.0f, TerrainAlphaCodec::FlagAlphaBlend) == 0xFFFF);
    CHECK(TerrainAlphaCodec::Pack(-1.0f, TerrainAlphaCodec::FlagMin) == 0x0001);
    // 0.5 × 65535 = 32767.5 → 자름 32767 = 0x7FFF → & 0xFFFC = 0x7FFC → | 2.
    CHECK(TerrainAlphaCodec::Pack(0.5f, TerrainAlphaCodec::FlagMax) == 0x7FFE);
    CHECK(TerrainAlphaCodec::UnpackAlpha(0xFFFC) == 1.0f);
    CHECK(TerrainAlphaCodec::UnpackAlpha(0x0003) == 0.0f);
    CHECK(TerrainAlphaCodec::UnpackFlags(0x7FFE) == TerrainAlphaCodec::FlagMax);

    // 14 bit alpha 풀기와 LegacyAlphaBlend ExtractAlpha는 모든 값에서 같은 float다.
    for (uint32 value = 0; value <= 0xFFFFu; ++value) {
        const uint16 packed = static_cast<uint16>(value);
        if (TerrainAlphaCodec::UnpackAlpha(packed) != ReferenceExtractAlpha(packed) ||
            TerrainAlphaCodec::UnpackAlpha(packed) != ReferenceUnpackHeightAlpha(packed)) {
            CHECK(false);
            break;
        }
    }
}

TEST(TerrainTools_BlendHeightAdditive) {
    using Mode = TerrainHeightBlendMode;
    CHECK(TerrainMerge::BlendHeight(Mid, Relative(100), 0, Mode::Additive, 1.0f) == Relative(100));
    CHECK(TerrainMerge::BlendHeight(Mid, Relative(100), 0, Mode::Additive, -1.0f) ==
          Relative(-100));
    CHECK(TerrainMerge::BlendHeight(Relative(7), Relative(100), 0, Mode::Additive, 0.0f) ==
          Relative(7));
    // 반 칸은 짝수 쪽: 101 × 0.5 = 50.5 → 50, 103 × 0.5 = 51.5 → 52.
    CHECK(TerrainMerge::BlendHeight(Mid, Relative(101), 0, Mode::Additive, 0.5f) == Relative(50));
    CHECK(TerrainMerge::BlendHeight(Mid, Relative(103), 0, Mode::Additive, 0.5f) == Relative(52));
    // 끝 값에서 자른다.
    CHECK(TerrainMerge::BlendHeight(65000, 65535, 0, Mode::Additive, 1.0f) == 65535);
    CHECK(TerrainMerge::BlendHeight(100, 0, 0, Mode::Additive, 1.0f) == 0);
}

TEST(TerrainTools_BlendHeightLegacyAlphaBlend) {
    using Mode = TerrainHeightBlendMode;
    const uint16 raiseOnly = TerrainAlphaCodec::Pack(0.0f, TerrainAlphaCodec::FlagMax);
    const uint16 lowerOnly = TerrainAlphaCodec::Pack(0.0f, TerrainAlphaCodec::FlagMin);
    const uint16 both = TerrainAlphaCodec::Pack(0.0f, TerrainAlphaCodec::FlagAlphaBlend);
    const uint16 none = TerrainAlphaCodec::Pack(0.0f, TerrainAlphaCodec::FlagAdditive);

    // β = 0이면 N = a · Hₗ. 올림 표지는 위로만, 내림 표지는 아래로만 바꾼다.
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(50), raiseOnly, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(50));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(5), raiseOnly, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(10));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(5), lowerOnly, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(5));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(50), lowerOnly, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(10));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(-50), both, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(-50));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(50), none, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(10));

    // β = 1이면 N = a · Hₗ + H.
    const uint16 fullRaise = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMax);
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(30), fullRaise, Mode::LegacyAlphaBlend,
                                    1.0f) == Relative(40));
}

TEST(TerrainTools_BlendHeightAlphaBlend) {
    using Mode = TerrainHeightBlendMode;
    const uint16 blendFull = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAlphaBlend);
    const uint16 minFull = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMin);
    const uint16 maxFull = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagMax);
    const uint16 addFull = TerrainAlphaCodec::Pack(1.0f, TerrainAlphaCodec::FlagAdditive);
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(90), blendFull, Mode::AlphaBlend,
                                    1.0f) == Relative(90));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(90), blendFull, Mode::AlphaBlend,
                                    0.5f) == Relative(50));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(90), minFull, Mode::AlphaBlend, 1.0f) ==
          Relative(10));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(-90), minFull, Mode::AlphaBlend, 1.0f) ==
          Relative(-90));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(90), maxFull, Mode::AlphaBlend, 1.0f) ==
          Relative(90));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(-90), maxFull, Mode::AlphaBlend, 1.0f) ==
          Relative(10));
    CHECK(TerrainMerge::BlendHeight(Relative(10), Relative(90), addFull, Mode::AlphaBlend, 1.0f) ==
          Relative(100));
}

// layer마다 양자화: 0.5 + 0.5를 마지막에 한 번 반올림하면 1이지만
// layer마다 반올림하면 0 + 0 = 0이다.
TEST(TerrainTools_MergeHeightsQuantizesPerLayer) {
    const uint16 plusOne[1] = {Relative(1)};
    uint16 output[1] = {0};
    TerrainHeightMergeLayer layers[2];
    for (TerrainHeightMergeLayer& layer : layers) {
        layer.heights = Span<const uint16>(plusOne);
        layer.alpha = 0.5f;
    }

    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Mid);

    // 더하기·빼기를 섞어도 마찬가지다: +3 × 0.5 = 1.5 → 2, 그 뒤 −1 × 0.5 → 1.5 → 2.
    const uint16 plusThree[1] = {Relative(3)};
    const uint16 minusOne[1] = {Relative(-1)};
    layers[0].heights = Span<const uint16>(plusThree);
    layers[1].heights = Span<const uint16>(minusOne);
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Relative(2));
}

TEST(TerrainTools_MergeHeightsLayersAndErrors) {
    uint16 output[3] = {1, 2, 3};
    REQUIRE(
        TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(), Span<uint16>(output)));
    for (const uint16 value : output) {
        CHECK(value == Mid);
    }

    const uint16 base[3] = {Relative(10), Relative(20), Relative(30)};
    const uint16 extra[3] = {Relative(1), Relative(1), Relative(1)};
    TerrainHeightMergeLayer layers[2];
    layers[0].heights = Span<const uint16>(base);
    layers[1].heights = Span<const uint16>(extra);
    layers[1].visible = false;
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Relative(10) && output[1] == Relative(20) && output[2] == Relative(30));

    // 숨긴 layer는 평면이 틀려도 보지 않는다.
    layers[1].heights = Span<const uint16>(extra, 1);
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));

    const auto expectRejected = [&](const TerrainHeightMergeLayer& bad) {
        uint16 untouched[3] = {7, 8, 9};
        const TerrainHeightMergeLayer one[1] = {bad};
        auto merged = TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(one),
                                                 Span<uint16>(untouched));
        CHECK(!merged && merged.Error() == ErrorCode::InvalidArgument);
        CHECK(untouched[0] == 7 && untouched[1] == 8 && untouched[2] == 9);
    };

    TerrainHeightMergeLayer shortPlane;
    shortPlane.heights = Span<const uint16>(base, 2);
    expectRejected(shortPlane);

    TerrainHeightMergeLayer missingAlpha;
    missingAlpha.heights = Span<const uint16>(base);
    missingAlpha.blendMode = TerrainHeightBlendMode::LegacyAlphaBlend;
    expectRejected(missingAlpha);

    TerrainHeightMergeLayer notFinite;
    notFinite.heights = Span<const uint16>(base);
    notFinite.alpha = platform::PlatformMath::Infinity<float>();
    expectRejected(notFinite);

    TerrainHeightMergeLayer notANumber;
    notANumber.heights = Span<const uint16>(base);
    notANumber.alpha = platform::PlatformMath::QuietNaN<float>();
    expectRejected(notANumber);

    // alpha는 UE HeightmapAlpha 범위 [−1, 1] 안이어야 한다.
    TerrainHeightMergeLayer tooLarge;
    tooLarge.heights = Span<const uint16>(base);
    tooLarge.alpha = 1.5f;
    expectRejected(tooLarge);
    tooLarge.alpha = -1.5f;
    expectRejected(tooLarge);

    TerrainHeightMergeLayer bounds[1];
    bounds[0].heights = Span<const uint16>(base);
    bounds[0].alpha = -1.0f;
    CHECK(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(bounds),
                                     Span<uint16>(output)));
    bounds[0].alpha = 1.0f;
    CHECK(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(bounds),
                                     Span<uint16>(output)));

    // 평면이 출력과 겹침(제자리 병합).
    uint16 inPlace[3] = {7, 8, 9};
    TerrainHeightMergeLayer aliased[1];
    aliased[0].heights = Span<const uint16>(inPlace);
    auto aliasedMerge = TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(aliased),
                                                   Span<uint16>(inPlace));
    CHECK(!aliasedMerge && aliasedMerge.Error() == ErrorCode::InvalidArgument);
    CHECK(inPlace[0] == 7 && inPlace[1] == 8 && inPlace[2] == 9);

    // Additive는 heightAlpha 길이를 보지 않는다.
    TerrainHeightMergeLayer additiveShortAlpha[1];
    additiveShortAlpha[0].heights = Span<const uint16>(base);
    additiveShortAlpha[0].heightAlpha = Span<const uint16>(base, 1);
    CHECK(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(additiveShortAlpha),
                                     Span<uint16>(output)));
}

// alpha 0인 layer는 건너뛴다(UE GetEnabledTargetTypeMask). LegacyAlphaBlend는 alpha 0이어도
// N = β · 앞 값이라 섞으면 값이 바뀌는 경우다: 앞 −1000, 올림, β = 0.5 → 섞으면 −500.
TEST(TerrainTools_MergeHeightsSkipsZeroAlpha) {
    const uint16 base[1] = {Relative(-1000)};
    const uint16 legacy[1] = {Relative(0)};
    const uint16 legacyAlpha[1] = {TerrainAlphaCodec::Pack(0.5f, TerrainAlphaCodec::FlagMax)};
    TerrainHeightMergeLayer layers[2];
    layers[0].heights = Span<const uint16>(base);
    layers[1].heights = Span<const uint16>(legacy);
    layers[1].heightAlpha = Span<const uint16>(legacyAlpha);
    layers[1].blendMode = TerrainHeightBlendMode::LegacyAlphaBlend;
    uint16 output[1] = {};

    layers[1].alpha = 0.0f;
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Relative(-1000));
    // 한 texel 함수로 섞으면 바뀐다 — 건너뛰기가 결과를 정한다는 확인.
    CHECK(TerrainMerge::BlendHeight(Relative(-1000), legacy[0], legacyAlpha[0],
                                    TerrainHeightBlendMode::LegacyAlphaBlend,
                                    0.0f) == Relative(-500));

    layers[1].alpha = -0.0f;
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Relative(-1000));

    // 건너뛰는 layer는 평면 길이도 보지 않는다.
    layers[1].heights = Span<const uint16>();
    REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers),
                                       Span<uint16>(output)));
    CHECK(output[0] == Relative(-1000));
}

// 무작위 layer 묶음(1–4개, 세 방식, alpha −1–1)을 UE 식 참조 계산과 정점마다 비교한다.
TEST(TerrainTools_MergeHeightsMatchesReference) {
    constexpr usize VertexCount = 257;
    constexpr int32 Trials = 200;
    SystemAllocator allocator;
    MergeTestRandom random;
    Array<uint16> heights(allocator);
    Array<uint16> alphas(allocator);
    Array<uint16> output(allocator);
    REQUIRE(heights.TryResize(VertexCount * 4));
    REQUIRE(alphas.TryResize(VertexCount * 4));
    REQUIRE(output.TryResize(VertexCount));
    for (int32 trial = 0; trial < Trials; ++trial) {
        const usize layerCount = 1 + random.Next() % 4;
        TerrainHeightMergeLayer layers[4];
        int modes[4] = {};
        for (usize layer = 0; layer < layerCount; ++layer) {
            modes[layer] = static_cast<int>(random.Next() % 3);
            layers[layer].blendMode = BlendModeOf(modes[layer]);
            // alpha 0(건너뛰는 layer)을 자주 섞는다.
            layers[layer].alpha =
                (random.Next() % 6) == 0
                    ? 0.0f
                    : static_cast<float>(static_cast<int32>(random.Next() % 2001) - 1000) / 1000.0f;
            layers[layer].visible = (random.Next() % 5) != 0;
            for (usize index = 0; index < VertexCount; ++index) {
                heights[layer * VertexCount + index] = static_cast<uint16>(random.Next());
                alphas[layer * VertexCount + index] = static_cast<uint16>(random.Next());
            }

            layers[layer].heights =
                Span<const uint16>(heights.Data() + layer * VertexCount, VertexCount);
            layers[layer].heightAlpha =
                Span<const uint16>(alphas.Data() + layer * VertexCount, VertexCount);
        }

        REQUIRE(TerrainMerge::MergeHeights(Span<const TerrainHeightMergeLayer>(layers, layerCount),
                                           output.View()));
        for (usize index = 0; index < VertexCount; ++index) {
            uint16 expected = Mid;
            for (usize layer = 0; layer < layerCount; ++layer) {
                // UE GetEnabledTargetTypeMask: 보이고 alpha != 0일 때만.
                if (!layers[layer].visible || layers[layer].alpha == 0.0f) {
                    continue;
                }

                expected = ReferenceMergeTexel(expected, heights[layer * VertexCount + index],
                                               alphas[layer * VertexCount + index], modes[layer],
                                               layers[layer].alpha);
            }

            if (output[index] != expected) {
                CHECK(output[index] == expected);
                return;
            }
        }
    }
}

} // namespace rocks::test::terrain_merge_height_tests_file
