#pragma once

#include "ProcessingGoldenImages.h"

// 위도·경도 → Cube 면 변환 golden의 경우 표다(Docs/Design/Renderer 28.10절 RS5h1). UE 원본
// probe(Tools/TextureProcessingProbe)와 시험(TextureBuildLongLatTests.cpp)이 같이 include한다.
// ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
namespace rocks::test::processing_golden {

// 경우 하나다: width × height 위도·경도 그림(선형 float RGBA 한 장)을 면 한 변 상한
// maxResolution(0 = 없음)으로 면 6장에 옮긴다.
struct LongLatCase {
    const char* name;
    unsigned seed;
    unsigned width;
    unsigned height;
    unsigned maxResolution;
};

inline constexpr LongLatCase LongLatCases[] = {
    // 면 한 변 하한 32 — 원본보다 큰 면(30 → 8 → 32).
    {"w30-floor", 3001, 30, 15, 0},
    {"w64-2to1", 3002, 64, 32, 0},
    // 2의 거듭제곱 아님(200 / 2 = 100 → 64).
    {"w200-npot", 3003, 200, 100, 0},
    // 상한 32 이하면 32.
    {"w256-max32", 3004, 256, 128, 32},
    // 상한이 2의 거듭제곱 아님(256 > 100 → 64).
    {"w512-max100", 3005, 512, 256, 100},
    // 가로·세로 1:1(UE는 비율을 검사하지 않는다).
    {"w256-square", 3006, 256, 256, 0},
};

inline constexpr unsigned LongLatCaseCount = sizeof(LongLatCases) / sizeof(LongLatCases[0]);

// 원본 그림을 쓴다(행 우선 RGBA): RGB는 HDR [0, 16], 알파 [0, 1].
inline void GenerateLongLatSource(const LongLatCase& one, float* texels) {
    const unsigned count = one.width * one.height;
    for (unsigned index = 0; index < count; ++index) {
        float* out = texels + index * 4;
        for (unsigned channel = 0; channel < 3; ++channel) {
            out[channel] =
                static_cast<float>(Hash(one.seed, index, channel, 13) % 16001u) / 1000.0f;
        }

        out[3] = static_cast<float>(Hash(one.seed, index, 3, 13) % 1001u) / 1000.0f;
    }
}

} // namespace rocks::test::processing_golden
