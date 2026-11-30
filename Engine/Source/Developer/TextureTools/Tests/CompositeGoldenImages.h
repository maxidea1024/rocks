#pragma once

#include "ProcessingGoldenImages.h"

// 합성(CompositeTexture) golden의 경우 표다(Docs/Design/AssetSystem 12.18 TP4). UE 원본 probe
// (Tools/TextureProcessingProbe)와 시험(TextureBuildCompositeTests.cpp)이 같이 include한다.
// ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
namespace rocks::test::processing_golden {

// 경우 하나다: 법선 원본(선형 float — 법선 사슬 입력)과 대상 roughness 사슬(mip마다 해시 값 —
// 크기는 mip 0을 반씩, 1×1까지), 모드(UE ECompositeTextureMode 값 1–4), power, 새 경로.
struct CompositeCase {
    const char* name;
    unsigned seed;
    unsigned normalX;
    unsigned normalY;
    unsigned normalSlices;
    unsigned destX;
    unsigned destY;
    unsigned destSlices;
    unsigned mode;
    float power;
    bool useNewMipFilter;
};

inline constexpr CompositeCase CompositeCases[] = {
    {"same-a-new", 1001, 16, 16, 1, 16, 16, 1, 4, 1.0f, true},
    {"same-a-old", 1002, 16, 16, 1, 16, 16, 1, 4, 1.0f, false},
    {"normal-smaller-r", 1003, 8, 8, 1, 32, 32, 1, 1, 1.0f, true},
    {"normal-larger-g", 1004, 32, 32, 1, 8, 8, 1, 2, 2.0f, false},
    {"stretch-b-new", 1005, 16, 8, 1, 16, 16, 1, 3, 0.5f, true},
    {"stretch-a-old", 1006, 20, 12, 1, 16, 16, 1, 4, 1.0f, false},
    {"clamp-12x10-new", 1007, 12, 10, 1, 12, 10, 1, 4, 1.0f, true},
    {"clamp-12x10-old", 1008, 12, 10, 1, 12, 10, 1, 1, 1.5f, false},
    {"slices-same", 1009, 8, 8, 2, 8, 8, 2, 4, 1.0f, true},
    // slice 2인데 같은 크기 법선 mip이 없어 늘려야 한다 — 실패.
    {"slices-stretch-fails", 1010, 8, 4, 2, 8, 8, 2, 4, 1.0f, true},
};

inline constexpr unsigned CompositeCaseCount = sizeof(CompositeCases) / sizeof(CompositeCases[0]);

// 법선 원본을 쓴다(평면마다 행 우선 RGBA): x·y는 [0.15, 0.85], z는 [0.55, 1.0], 알파 1 — 길이가
// 1이 아닌 법선(정규화 대상).
inline void GenerateCompositeNormal(const CompositeCase& one, float* texels) {
    const unsigned count = one.normalX * one.normalY * one.normalSlices;
    for (unsigned index = 0; index < count; ++index) {
        float* out = texels + index * 4;
        const unsigned hx = Hash(one.seed, index, 0, 7);
        const unsigned hy = Hash(one.seed, index, 1, 7);
        const unsigned hz = Hash(one.seed, index, 2, 7);
        out[0] = static_cast<float>(150 + static_cast<int>(hx % 701u)) / 1000.0f;
        out[1] = static_cast<float>(150 + static_cast<int>(hy % 701u)) / 1000.0f;
        out[2] = static_cast<float>(550 + static_cast<int>(hz % 451u)) / 1000.0f;
        out[3] = 1.0f;
    }
}

// 대상 mip level의 크기다(mip 0을 반씩, 최소 1).
inline constexpr unsigned CompositeDestSize(unsigned size, unsigned level) {
    const unsigned shifted = size >> level;
    return shifted == 0 ? 1u : shifted;
}

// 대상 mip 수다(긴 축이 1이 될 때까지).
inline constexpr unsigned CompositeDestLevels(const CompositeCase& one) {
    unsigned longest = one.destX > one.destY ? one.destX : one.destY;
    unsigned levels = 1;
    while (longest > 1) {
        longest >>= 1;
        ++levels;
    }

    return levels;
}

// 대상 mip level을 쓴다(roughness 값 [0.05, 0.95] — 모든 채널).
inline void GenerateCompositeDest(const CompositeCase& one, unsigned level, float* texels) {
    const unsigned count = CompositeDestSize(one.destX, level) *
                           CompositeDestSize(one.destY, level) * one.destSlices * 4;
    for (unsigned index = 0; index < count; ++index) {
        const unsigned h = Hash(one.seed + 50000u, index, level, 8);
        texels[index] = static_cast<float>(50 + static_cast<int>(h % 901u)) / 1000.0f;
    }
}

} // namespace rocks::test::processing_golden
