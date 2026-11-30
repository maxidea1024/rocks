#pragma once

#include "ProcessingGoldenImages.h"

// Downscale golden의 경우 표다(Docs/Design/AssetSystem 12.18 TP3). UE 원본 probe
// (Tools/TextureProcessingProbe)와 시험(TextureBuildDownscaleTests.cpp)이 같이 include한다.
// ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
namespace rocks::test::processing_golden {

// 크기 경우다(UE GetDownscaleFinalSizeAndClampedDownscale 입력).
struct DownscaleSizeCase {
    unsigned sizeX;
    unsigned sizeY;
    float downscale;
    bool useNewMipFilter;
};

inline constexpr DownscaleSizeCase DownscaleSizeCases[] = {
    // 새 경로: 블록 정렬(가로가 긴·세로가 긴), 비정렬, 8 초과(잘림), 블록 0 → 1, 1 근처.
    {64, 32, 3.0f, true},
    {32, 96, 2.5f, true},
    {48, 48, 1.01f, true},
    {16384, 4096, 7.9f, true},
    {30, 17, 3.0f, true},
    {7, 5, 8.0f, true},
    {40, 40, 12.0f, true},
    {8, 4, 8.0f, true},
    {12, 4, 1.5f, true},
    {1, 1, 4.0f, true},
    // 옛 경로: 올림, GCD 격자(가장 가까운 칸·0이면 한 칸), 비정렬.
    {64, 32, 3.0f, false},
    {48, 32, 3.0f, false},
    {100, 60, 7.3f, false},
    {36, 28, 2.0f, false},
    {33, 21, 2.2f, false},
    {7, 5, 8.0f, false},
    {40, 40, 12.0f, false},
    {16384, 12288, 5.5f, false},
    {1, 1, 4.0f, false},
};

inline constexpr unsigned DownscaleSizeCaseCount =
    sizeof(DownscaleSizeCases) / sizeof(DownscaleSizeCases[0]);

// 그림 경우다(options는 UE·Rocks 공통 ETextureDownscaleOptions 값 — 0 Default, 1 Unfiltered, 2
// SimpleAverage, 3–13 Sharpen0–10).
struct DownscaleImageCase {
    unsigned seed;
    unsigned sizeX;
    unsigned sizeY;
    float downscale;
    unsigned options;
    bool useNewMipFilter;
};

// 옛 경로: 옵션 다섯(Unfiltered·SimpleAverage·Sharpen0·5·10) × 배율 넷 × 크기 둘(블록 정렬·비정렬).
inline constexpr unsigned LegacyOptions[] = {1, 2, 3, 8, 13};
inline constexpr float LegacyRatios[] = {2.0f, 3.0f, 5.5f, 8.0f};
// 새 경로: 옵션 14개 × 구성 셋(정렬 배율 2, 비정렬 3.5, 두 축 모두 같은 길이가 되는 12×4 배율 1.5).
inline constexpr unsigned NewOptionCount = 14;
inline constexpr unsigned NewConfigCount = 3;
inline constexpr unsigned LegacyImageCaseCount = 5 * 4 * 2;
// 큰 새 경로 point(Unfiltered) 경우: stbir float 범위 판정·유리수 근사 주기가 정확식과 갈리는
// 크기(5162 → 2065, 8191 → 2730, 6000 → 2400).
inline constexpr unsigned BigPointCaseCount = 3;
inline constexpr unsigned DownscaleImageCaseCount =
    LegacyImageCaseCount + NewOptionCount * NewConfigCount + BigPointCaseCount;
inline constexpr unsigned DownscaleMaxTexels = 24 * 17;

inline constexpr DownscaleImageCase DownscaleImageCaseAt(unsigned index) {
    if (index < LegacyImageCaseCount) {
        const bool aligned = index % 2 == 0;
        return DownscaleImageCase{601u + index,
                                  aligned ? 24u : 23u,
                                  aligned ? 16u : 17u,
                                  LegacyRatios[(index / 2) % 4],
                                  LegacyOptions[index / 8],
                                  false};
    }

    if (index >= LegacyImageCaseCount + NewOptionCount * NewConfigCount) {
        const unsigned big = index - LegacyImageCaseCount - NewOptionCount * NewConfigCount;
        const unsigned widths[BigPointCaseCount] = {5162, 8191, 6000};
        const float bigRatios[BigPointCaseCount] = {2.5f, 3.0f, 2.5f};
        return DownscaleImageCase{801u + big, widths[big], 2, bigRatios[big], 1, true};
    }

    const unsigned rest = index - LegacyImageCaseCount;
    const unsigned config = rest % NewConfigCount;
    const unsigned options = rest / NewConfigCount;
    const unsigned sizesX[NewConfigCount] = {24, 23, 12};
    const unsigned sizesY[NewConfigCount] = {16, 17, 4};
    const float ratios[NewConfigCount] = {2.0f, 3.5f, 1.5f};
    return DownscaleImageCase{701u + rest,    sizesX[config], sizesY[config],
                              ratios[config], options,        true};
}

// texels에 sizeX × sizeY × RGBA float를 쓴다(값 [−0.1, 1.2]).
inline void GenerateDownscale(const DownscaleImageCase& one, float* texels) {
    const unsigned count = one.sizeX * one.sizeY * 4;
    for (unsigned index = 0; index < count; ++index) {
        const unsigned h = Hash(one.seed, index / 4, index % 4, 5);
        texels[index] = static_cast<float>(static_cast<int>(h % 1301u) - 100) / 1000.0f;
    }
}

} // namespace rocks::test::processing_golden
