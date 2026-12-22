#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/PostColorGpu.h>

// LUT 셰이더 상수 텍스처의 칸이다(Docs/Design/Renderer 51.8.3절 PP5a). 번호는
// /Engine/Private/PostProcess/Color/ColorLutValues.rsh와 같다. 텍스처는 높이 1의 RGBA32Float이다.
namespace rocks::render::color_lut {

inline constexpr uint32 Film = 0;
inline constexpr uint32 FilmMore = 1;
inline constexpr uint32 WhiteBalance = 2;
inline constexpr uint32 Grades = 5;
inline constexpr uint32 GradeStride = 5;
inline constexpr uint32 GradeRange = 20;
inline constexpr uint32 Polynomial = 21;
inline constexpr uint32 FadeScale = 22;
inline constexpr uint32 FadeOverlay = 23;
inline constexpr uint32 Weights = 24;
inline constexpr uint32 Options = 25;
inline constexpr uint32 Heights = 26;
inline constexpr uint32 Output = 27;
inline constexpr uint32 OutputMatrix = 28;
inline constexpr uint32 ValueCount = 31;

inline constexpr uint32 Aces2ApToCone = 0;
inline constexpr uint32 Aces2ConeToLimit = 3;
inline constexpr uint32 Aces2LimitToOutput = 6;
inline constexpr uint32 Aces2MainDisplay = 9;
inline constexpr uint32 Aces2SdrLimitToCone = 14;
inline constexpr uint32 Aces2SdrConeToAP1 = 17;
inline constexpr uint32 Aces2SdrDisplay = 20;
inline constexpr uint32 Aces2ValueCount = 25;

inline constexpr uint32 Aces1Ends = 0;
inline constexpr uint32 Aces1Middle = 1;
inline constexpr uint32 Aces1Low = 2;
inline constexpr uint32 Aces1High = 3;
inline constexpr uint32 Aces1Last = 4;
inline constexpr uint32 Aces1ToOutput = 5;
inline constexpr uint32 Aces1ValueCount = 8;

struct Value {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

// values는 각각 ValueCount·Aces2ValueCount·Aces1ValueCount칸이다.
void FillCombineValues(const PostSettings& settings, const PostColorInputs& inputs,
                       Span<Value> values) noexcept;
// 배율은 톤 곡선 앞에서 장면 색에 곱한다.
void FillAces2Values(const Aces2Constants& constants, float sceneColorMultiplier,
                     Span<Value> values) noexcept;
// output은 화면에 낼 색역이다.
void FillAces1Values(const Aces1ToneCurve& curve, ColorGamut output, float sceneColorMultiplier,
                     float gamutCompression, Span<Value> values) noexcept;

} // namespace rocks::render::color_lut
