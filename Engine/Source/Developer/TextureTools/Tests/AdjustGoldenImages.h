#pragma once

#include "ProcessingGoldenImages.h"

// 색 보정·chroma key·Bokeh·알파 min·max·알파 판정 golden의 경우 표다(Docs/Design/AssetSystem 12.18
// TP2b). UE 원본 probe(Tools/TextureProcessingProbe)와 시험(TextureBuildAdjustTests.cpp)이 같이
// include한다. ProcessingGoldenImages.h와 같이 Rocks 헤더·표준 헤더 없이 기본 타입만 쓴다.
//
// 사용 예:
//   for (const processing_golden::AdjustCase& one : processing_golden::AdjustCases) {
//       float texels[processing_golden::AdjustMaxTexels * 4];
//       processing_golden::GenerateAdjust(one, decodedKey, texels);
//   }
namespace rocks::test::processing_golden {

// 보정 그림 종류다.
enum AdjustPattern : unsigned {
    // RGB [−0.2, 1.3](음수 RGB — 옛 경로 S > 1), 알파 [−0.1, 1.1].
    AdjustWide,
    // HDR 값: RGB [0, 4], 알파 [0, 1].
    AdjustHdr,
    // 키 색이 섞인 그림: texel 번호 % 4가 0이면 키 색, 1이면 한 채널이 키 + 임계값, 2면 키 −
    // 임계값의 절반, 3이면 AdjustWide 값.
    AdjustKeyMix,
};

// 보정 경우 하나다(값은 텍스처 값 그대로 — UE FColorAdjustmentParameters 순서).
struct AdjustCase {
    const char* name;
    AdjustPattern pattern;
    unsigned seed;
    unsigned sizeX;
    unsigned sizeY;
    float brightness;
    float brightnessCurve;
    float vibrance;
    float saturation;
    float rgbCurve;
    float hue;
    float minAlpha;
    float maxAlpha;
    bool chromaKey;
    float chromaKeyThreshold;
    // 키 색 8비트 RGBA다(UE FColor — FLinearColor(FColor)로 디코딩).
    unsigned char key[4];
    bool hdrSource;
    bool useNewMipFilter;
};

inline constexpr unsigned AdjustMaxTexels = 64;

// 보정 칸 묶음이다(경로·HDR마다 같은 묶음을 돈다).
struct AdjustSet {
    const char* name;
    float brightness;
    float brightnessCurve;
    float vibrance;
    float saturation;
    float rgbCurve;
    float hue;
    float minAlpha;
    float maxAlpha;
};

inline constexpr AdjustSet AdjustSets[] = {
    {"Default", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"Brightness", 1.3f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"BrightnessCurve", 1.0f, 2.2f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"BrightnessCurveLow", 0.8f, 0.45f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"Vibrance", 1.0f, 1.0f, 0.6f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"VibranceOver", 1.0f, 1.0f, 1.7f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"Desaturate", 1.0f, 1.0f, 0.0f, 0.4f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"Saturate", 1.0f, 1.0f, 0.0f, 1.7f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"Hue", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 90.0f, 0.0f, 1.0f},
    {"HueNegative", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, -30.0f, 0.0f, 1.0f},
    {"HueTurn", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 360.0f, 0.0f, 1.0f},
    {"HueOver", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 725.5f, 0.0f, 1.0f},
    {"RgbCurve", 1.0f, 1.0f, 0.0f, 1.0f, 0.5f, 0.0f, 0.0f, 1.0f},
    {"RgbCurveNegative", 1.0f, 1.0f, 0.0f, 1.0f, -1.5f, 0.0f, 0.0f, 1.0f},
    {"AlphaRange", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.2f, 0.8f},
    {"AlphaInverted", 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.9f, 0.1f},
    // 1e-4 이내(float 차 9.0e-5)는 NeedAdjust가 끄지만 다른 칸이 켜지면 정확 비교(!= 1)로 적용된다.
    {"NearOneWithHue", 1.00009f, 1.0f, 0.0f, 0.99991f, 1.0f, 30.0f, 0.00009f, 0.99991f},
    {"NearOneOnly", 1.00009f, 1.00009f, 0.00009f, 0.99991f, 1.00009f, 0.00009f, 0.00009f, 0.99991f},
    // 1e-4를 넘는 값(float 차 1.00017e-4)은 NeedAdjust가 켠다.
    {"JustOverNear", 1.0001f, 1.0f, 0.0f, 0.9999f, 1.0f, 0.0f, 0.0f, 1.0f},
    {"All", 1.2f, 1.4f, 0.5f, 0.8f, 0.9f, 200.0f, 0.1f, 0.95f},
};

inline constexpr unsigned AdjustSetCount = sizeof(AdjustSets) / sizeof(AdjustSets[0]);

// 보정 경우 수다: 묶음 × (새·옛) × (LDR·HDR) + chroma key 경우 + LDR 음수 밝기.
inline constexpr unsigned ChromaCaseCount = 6;
inline constexpr unsigned AdjustExtraCount = 2;
inline constexpr unsigned AdjustCaseCount = AdjustSetCount * 4 + ChromaCaseCount + AdjustExtraCount;

inline constexpr AdjustCase MakeSetCase(const AdjustSet& set, bool useNew, bool hdr) {
    return AdjustCase{set.name,
                      hdr ? AdjustHdr : AdjustWide,
                      101u + (useNew ? 7u : 0u) + (hdr ? 13u : 0u),
                      8,
                      5,
                      set.brightness,
                      set.brightnessCurve,
                      set.vibrance,
                      set.saturation,
                      set.rgbCurve,
                      set.hue,
                      set.minAlpha,
                      set.maxAlpha,
                      false,
                      1.0f / 255.0f,
                      {255, 0, 255, 255},
                      hdr,
                      useNew};
}

// 경우 번호 index의 경우다(묶음 × 경로 × HDR 다음에 chroma key·음수 밝기 경우).
inline constexpr AdjustCase AdjustCaseAt(unsigned index) {
    if (index < AdjustSetCount * 4) {
        const AdjustSet& set = AdjustSets[index / 4];
        return MakeSetCase(set, (index & 1u) != 0, (index & 2u) != 0);
    }

    const unsigned extra = index - AdjustSetCount * 4;
    AdjustCase one = MakeSetCase(AdjustSets[0], (extra & 1u) != 0, false);
    one.pattern = AdjustKeyMix;
    one.seed = 300u + extra;
    one.chromaKey = true;
    switch (extra) {
    case 0:
    case 1:
        one.name = "ChromaKey";
        break;
    case 2:
    case 3:
        // 알파 ≠ 255인 키, 넓은 임계값, 보정과 함께.
        one.name = "ChromaKeyAlphaWide";
        one.key[1] = 77;
        one.key[3] = 128;
        one.chromaKeyThreshold = 0.05f;
        one.hue = 45.0f;
        one.minAlpha = 0.1f;
        break;
    case 4:
    case 5:
        one.name = "ChromaKeyZeroThreshold";
        one.key[0] = 12;
        one.key[2] = 200;
        one.chromaKeyThreshold = 0.0f;
        break;
    default:
        // 음수 밝기 + 곡선(음수 밑·정수 아닌 지수 — LDR은 자르기가 NaN을 1로 바꾼다).
        one = MakeSetCase(AdjustSets[0], extra == ChromaCaseCount + 1, false);
        one.name = "NegativeBrightness";
        one.brightness = -0.5f;
        one.brightnessCurve = 0.5f;
        one.vibrance = 0.3f;
        break;
    }

    return one;
}

// texels에 sizeX × sizeY × RGBA float를 쓴다. key는 디코딩한 키 색(FLinearColor(FColor))이다.
inline void GenerateAdjust(const AdjustCase& one, const float* key, float* texels) {
    const unsigned count = one.sizeX * one.sizeY;
    for (unsigned index = 0; index < count; ++index) {
        float* out = texels + index * 4;
        for (unsigned channel = 0; channel < 4; ++channel) {
            const unsigned h = Hash(one.seed, index, channel, 0);
            int milli = 0;
            if (one.pattern == AdjustHdr) {
                milli = channel == 3 ? static_cast<int>(h % 1001u) : static_cast<int>(h % 4001u);
            } else {
                milli = channel == 3 ? static_cast<int>(h % 1201u) - 100
                                     : static_cast<int>(h % 1501u) - 200;
            }

            out[channel] = static_cast<float>(milli) / 1000.0f;
        }

        if (one.pattern == AdjustKeyMix && index % 4 != 3) {
            const unsigned shifted = (index / 4) % 4;
            for (unsigned channel = 0; channel < 4; ++channel) {
                out[channel] = key[channel];
            }

            if (index % 4 == 1) {
                out[shifted] = key[shifted] + one.chromaKeyThreshold;
            } else if (index % 4 == 2) {
                out[shifted] = key[shifted] - one.chromaKeyThreshold * 0.5f;
            }
        }
    }
}

// Bokeh 경우다(그림은 sizeX × sizeY × slices, 값 범위는 [low, high] 천분율).
struct BokehCase {
    const char* name;
    unsigned seed;
    unsigned sizeX;
    unsigned sizeY;
    unsigned slices;
    int lowMilli;
    int highMilli;
};

inline constexpr BokehCase BokehCases[] = {
    {"Noise", 401, 9, 7, 1, 0, 1000},
    {"Wide", 402, 6, 5, 1, -300, 1500},
    {"Slices", 403, 5, 4, 3, 0, 900},
    // 평균 휘도 < 0.001(배율 하한) — 음수 값 포함.
    {"Dark", 404, 7, 3, 1, -2, 2},
    {"Single", 405, 1, 1, 1, 100, 600},
};

inline constexpr unsigned BokehCaseCount = sizeof(BokehCases) / sizeof(BokehCases[0]);
inline constexpr unsigned BokehMaxTexels = 64;

inline void GenerateBokeh(const BokehCase& one, float* texels) {
    const unsigned count = one.sizeX * one.sizeY * one.slices;
    const unsigned span = static_cast<unsigned>(one.highMilli - one.lowMilli) + 1u;
    for (unsigned index = 0; index < count * 4; ++index) {
        const unsigned h = Hash(one.seed, index / 4, index % 4, 1);
        texels[index] = static_cast<float>(one.lowMilli + static_cast<int>(h % span)) / 1000.0f;
    }
}

// 알파 min·max 경우다(그림 sizeX × sizeY × slices — 화소 수 32 이하·초과, 특수값 위치).
enum AlphaSpecial : unsigned {
    // 해시 알파만.
    AlphaPlain,
    // 첫 texel NaN.
    AlphaNanFirst,
    // 가운데 texel NaN.
    AlphaNanMiddle,
    // 마지막 texel NaN.
    AlphaNanLast,
    // 한 행 전체 NaN(행 접기).
    AlphaNanRow,
    // +Inf·−Inf 섞임.
    AlphaInfinity,
    // +0·−0만.
    AlphaSignedZero,
};

struct AlphaRangeCase {
    const char* name;
    unsigned seed;
    unsigned sizeX;
    unsigned sizeY;
    unsigned slices;
    AlphaSpecial special;
};

inline constexpr AlphaRangeCase AlphaRangeCases[] = {
    {"TinyPlain", 501, 4, 4, 1, AlphaPlain},         {"TinyNanFirst", 502, 4, 4, 2, AlphaNanFirst},
    {"TinyNanMiddle", 503, 5, 3, 1, AlphaNanMiddle}, {"TinyNanLast", 504, 8, 4, 1, AlphaNanLast},
    {"TinyInfinity", 505, 3, 3, 1, AlphaInfinity},   {"TinyZero", 506, 2, 2, 1, AlphaSignedZero},
    {"RowsPlain", 507, 7, 6, 1, AlphaPlain},         {"RowsNanFirst", 508, 6, 6, 1, AlphaNanFirst},
    {"RowsNanMiddle", 509, 5, 7, 2, AlphaNanMiddle}, {"RowsNanLast", 510, 9, 4, 1, AlphaNanLast},
    {"RowsNanRow", 511, 6, 6, 1, AlphaNanRow},       {"RowsInfinity", 512, 6, 6, 1, AlphaInfinity},
    {"RowsZero", 513, 6, 6, 1, AlphaSignedZero},
};

inline constexpr unsigned AlphaRangeCaseCount =
    sizeof(AlphaRangeCases) / sizeof(AlphaRangeCases[0]);
inline constexpr unsigned AlphaRangeMaxTexels = 128;

// nan·inf는 호출자가 bit로 만든 0x7FC00000·0x7F800000이다(이 헤더는 bit 변환 helper를 쓰지 않는다).
inline void GenerateAlphaRange(const AlphaRangeCase& one, float nan, float inf, float* texels) {
    const unsigned count = one.sizeX * one.sizeY * one.slices;
    for (unsigned index = 0; index < count; ++index) {
        float* out = texels + index * 4;
        for (unsigned channel = 0; channel < 4; ++channel) {
            const unsigned h = Hash(one.seed, index, channel, 2);
            out[channel] = static_cast<float>(static_cast<int>(h % 1201u) - 100) / 1000.0f;
        }

        float& alpha = out[3];
        switch (one.special) {
        case AlphaNanFirst:
            alpha = index == 0 ? nan : alpha;
            break;
        case AlphaNanMiddle:
            alpha = index == count / 2 ? nan : alpha;
            break;
        case AlphaNanLast:
            alpha = index + 1 == count ? nan : alpha;
            break;
        case AlphaNanRow:
            alpha = index / one.sizeX == 2 ? nan : alpha;
            break;
        case AlphaInfinity:
            alpha = index % 5 == 1 ? inf : (index % 5 == 3 ? -inf : alpha);
            break;
        case AlphaSignedZero:
            alpha = index % 2 == 0 ? 0.0f : -0.0f;
            break;
        default:
            break;
        }
    }
}

// 알파 판정 경우다(원본 알파 min·max와 설정 — 보정 칸은 AdjustSets 번호).
struct AlphaJudgeCase {
    const char* name;
    float minimum;
    float maximum;
    unsigned adjustSet;
    bool useNewMipFilter;
    bool chromaKey;
    bool bokeh;
    bool hdrSource;
};

inline constexpr AlphaJudgeCase AlphaJudgeCases[] = {
    {"Opaque", 1.0f, 1.0f, 0, true, false, false, false},
    {"Threshold", 254.5f / 255.0f, 1.0f, 0, true, false, false, false},
    {"AboveThreshold", 254.6f / 255.0f, 1.0f, 0, false, false, false, false},
    {"Transparent", 0.2f, 1.0f, 0, false, false, false, false},
    {"ChromaKey", 1.0f, 1.0f, 0, true, true, false, false},
    {"Bokeh", 1.0f, 1.0f, 0, false, false, true, false},
    {"MinAlphaNew", 1.0f, 1.0f, 14, true, false, false, false},
    {"MinAlphaOld", 1.0f, 1.0f, 14, false, false, false, false},
    {"InvertedNew", 0.0f, 1.0f, 15, true, false, false, false},
    {"InvertedOld", 0.0f, 1.0f, 15, false, false, false, false},
    {"InvertedOpaqueSource", 1.0f, 1.0f, 15, true, false, false, false},
    // 옛 경로는 알파를 자르지 않는다(HDR 원본 알파 > 1).
    {"OldOverOne", 1.5f, 3.0f, 14, false, false, false, true},
    {"NewOverOne", 1.5f, 3.0f, 14, true, false, false, true},
    {"OldNegative", -0.5f, 1.0f, 15, false, false, false, true},
    // 층 접기 결과(NaN → ±FLT_MAX).
    {"FoldedNan", 3.4028234663852886e38f, -3.4028234663852886e38f, 0, true, false, false, true},
    {"FoldedNanAdjust", 3.4028234663852886e38f, -3.4028234663852886e38f, 14, true, false, false,
     true},
    {"FoldedNanAdjustOld", 3.4028234663852886e38f, -3.4028234663852886e38f, 14, false, false, false,
     true},
    // 보정 칸이 1e-4 이내면 NeedAdjust가 거짓이라 Lerp를 하지 않는다: 원본 최소 알파 0.99805(문턱
    // 254.5/255 바로 위)는 Lerp(0.00009, 0.99991, ·)를 하면 문턱 아래로 내려간다.
    {"NearOneOnly", 0.99805f, 1.0f, 17, true, false, false, false},
    {"NearOneOnlyOld", 0.99805f, 1.0f, 17, false, false, false, false},
    // 같은 원본에 chroma key 없이 색조만 켜면(NeedAdjust 참) Lerp가 적용돼 투명이다.
    {"NearOneWithHue", 0.99805f, 1.0f, 16, true, false, false, false},
};

inline constexpr unsigned AlphaJudgeCaseCount =
    sizeof(AlphaJudgeCases) / sizeof(AlphaJudgeCases[0]);

} // namespace rocks::test::processing_golden
