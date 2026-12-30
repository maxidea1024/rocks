#pragma once

#include "ProcessingGoldenImages.h"

// YCoCg 블록 스케일 golden의 경우 표다(Docs/Design/AssetSystem 12.18 TP7). UE 원본 probe
// (Tools/TextureProcessingProbe)와 시험(TextureBuildYCoCgTests.cpp)이 같이 include한다.
// ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
namespace rocks::test::processing_golden {

// 경우 하나다: mip 0 크기 x × y, slice 수, mip 수(mip l은 한 변 max(1, n >> l)).
struct YCoCgCase {
    const char* name;
    unsigned seed;
    unsigned x;
    unsigned y;
    unsigned slices;
    unsigned levels;
};

inline constexpr YCoCgCase YCoCgCases[] = {
    // 블록 넷 — 블록마다 배율 4·2·1이 섞인다.
    {"8x8", 3001, 8, 8, 1, 1},
    // 남는 행·열.
    {"10x6", 3002, 10, 6, 1, 1},
    // 블록 없음.
    {"3x3", 3003, 3, 3, 1, 1},
    {"8x4-slices", 3004, 8, 4, 2, 1},
    // 16·8·4·2·1 — 한 변 < 4인 mip은 그대로.
    {"16-chain", 3005, 16, 16, 1, 5},
};

inline constexpr unsigned YCoCgCaseCount = sizeof(YCoCgCases) / sizeof(YCoCgCases[0]);

// mip level의 한 변이다.
inline constexpr unsigned YCoCgSize(unsigned size, unsigned level) {
    const unsigned shifted = size >> level;
    return shifted == 0 ? 1u : shifted;
}

// mip level을 쓴다(평면마다 행 우선 RGBA). R·G는 128/255 둘레로 4×4 블록마다 고른 폭(0.1·0.2·0.45 —
// 배율 4·2·1), B·A는 [0, 1].
inline void GenerateYCoCgLevel(const YCoCgCase& one, unsigned level, float* texels) {
    const unsigned width = YCoCgSize(one.x, level);
    const unsigned height = YCoCgSize(one.y, level);
    const float widths[3] = {0.1f, 0.2f, 0.45f};
    for (unsigned plane = 0; plane < one.slices; ++plane) {
        for (unsigned y = 0; y < height; ++y) {
            for (unsigned x = 0; x < width; ++x) {
                const unsigned index = (plane * height + y) * width + x;
                const unsigned block = (y / 4) * 64 + x / 4;
                const float spread = widths[Hash(one.seed, level, plane * 4096 + block, 5) % 3u];
                float* out = texels + index * 4;
                for (unsigned channel = 0; channel < 2; ++channel) {
                    const int offset =
                        static_cast<int>(Hash(one.seed + level, index, channel, 13) % 2001u) - 1000;
                    out[channel] = 128.0f / 255.0f + spread * static_cast<float>(offset) / 1000.0f;
                }

                out[2] = static_cast<float>(Hash(one.seed + level, index, 2, 13) % 1001u) / 1000.0f;
                out[3] = static_cast<float>(Hash(one.seed + level, index, 3, 13) % 1001u) / 1000.0f;
            }
        }
    }
}

} // namespace rocks::test::processing_golden
