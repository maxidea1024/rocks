#pragma once

#include "ProcessingGoldenImages.h"

// Angular mip 필터(TextureCube) golden의 경우 표다(Docs/Design/AssetSystem 12.18 TP6). UE 원본
// probe(Tools/TextureProcessingProbe)와 시험(TextureBuildAngularTests.cpp)이 같이 include한다.
// ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
namespace rocks::test::processing_golden {

// 경우 하나다: 면 한 변 extent인 큐브(면 6, 선형 float — 복사한 원본 mip 0)를 Angular 사슬로
// 만든다.
struct AngularCase {
    const char* name;
    unsigned seed;
    unsigned extent;
};

inline constexpr AngularCase AngularCases[] = {
    // mip 4개 — 원뿔 분모 0(모든 mip π/2).
    {"face8-mips4", 2001, 8},
    {"face16-mips5", 2002, 16},
    // 2의 거듭제곱 아님 — 출력 4, mip 3개(분모 부호 없는 감김), 홀수 원본 mip.
    {"face6-npot", 2003, 6},
    {"face32-mips6", 2004, 32},
    // UE 면별 비동기 갈래(원본 mip 128 이상).
    {"face128-async", 2005, 128},
};

inline constexpr unsigned AngularCaseCount = sizeof(AngularCases) / sizeof(AngularCases[0]);
// 원뿔 분모(GDiffuseConvolveMipLevel)다.
inline constexpr unsigned AngularDiffuseConvolveMipLevel = 4;

// 사슬 mip 수다(floor(log2(extent)) + 1 — UE NumOutputMips).
inline constexpr unsigned AngularMipCount(unsigned extent) {
    unsigned levels = 1;
    while (extent > 1) {
        extent >>= 1;
        ++levels;
    }

    return levels;
}

// 원본 면 6장을 쓴다(면마다 행 우선 RGBA): RGB는 HDR [0, 4], 알파 [0, 1].
inline void GenerateAngularFaces(const AngularCase& one, float* texels) {
    const unsigned count = one.extent * one.extent * 6;
    for (unsigned index = 0; index < count; ++index) {
        float* out = texels + index * 4;
        for (unsigned channel = 0; channel < 3; ++channel) {
            out[channel] = static_cast<float>(Hash(one.seed, index, channel, 11) % 4001u) / 1000.0f;
        }

        out[3] = static_cast<float>(Hash(one.seed, index, 3, 11) % 1001u) / 1000.0f;
    }
}

} // namespace rocks::test::processing_golden
