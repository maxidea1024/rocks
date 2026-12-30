#pragma once

#include <Base/Types.h>
#include <RenderData/PostColorSettings.h>
#include <RenderData/ViewColorSettings.h>
#include <Renderer/ColorSpaceMath.h>

// 색 보정과 톤 매핑 방식의 설정 규칙이다(Docs/Design/Renderer 51.8절 PP5a — UE
// PostProcessCombineLUTs.cpp·SceneView.cpp). GPU pass는 PostColorGpu.h다.
namespace rocks::render {

struct PostSettings;
struct ViewDesc;

inline constexpr float MaxColorMapping = 10.0f;
inline constexpr int32 MinColorLutSize = 16;
inline constexpr int32 MaxColorLutSize = 64;
inline constexpr int32 MaxInnerColorLutSize = 128;
inline constexpr float MaxAcesSceneColorMultiplier = 100.0f;

// 설정이 범위 안인지 본다. 범위 밖이면 이유(영어, 정적 문자열)를, 맞으면 null을 준다.
ROCKS_RENDERER_API const char* ValidateColorSettings(const ViewColorSettings& settings,
                                                     const ViewFade& fade,
                                                     const PostColorSettings& color) noexcept;

// view의 show flag(ViewDesc::colorGrading)와 설정 render.color.grading을 post에 적용한다: 어느
// 하나라도 꺼졌으면 post.color와 film* 값이 기본값이 된다. LUT 텍스처는 show flag를 끌 때만
// 없앤다(UE와 같다).
ROCKS_RENDERER_API void ResolveColorSettings(const ViewDesc& desc, PostSettings& post) noexcept;

// 쓸 톤 매핑 방식과, SDR 화면이 신호를 BT.1886으로 되돌리는가다. 뒤의 자동 값은 CVar로 덮어쓴
// 방식이 아니라 color의 방식을 따른다(UE와 같다).
ROCKS_RENDERER_API TonemappingMethod EffectiveTonemappingMethod(
    const PostColorSettings& color, const ViewColorSettings& settings) noexcept;
ROCKS_RENDERER_API bool UsesRec1886Display(const PostColorSettings& color,
                                           const ViewColorSettings& settings) noexcept;

// 흰색 균형이 있는가와, 선형 sRGB에 곱할 그 행렬이다. 없으면 항등이다.
ROCKS_RENDERER_API bool HasWhiteBalance(const PostColorSettings& color) noexcept;
ROCKS_RENDERER_API ColorMatrix WhiteBalanceMatrix(const PostColorSettings& color) noexcept;

// 표시 색을 옮기는 이차식 ax² + bx + c의 (a, b, c)다.
struct ColorPolynomial {
    float a;
    float b;
    float c;
};

ROCKS_RENDERER_API ColorPolynomial MappingPolynomial(const ViewColorSettings& settings) noexcept;

// 구간 하나의 보정을 rgb마다 곱할 값으로 푼 것이다(전체 보정과 넷째 값을 곱했다).
struct ColorGradeFactors {
    float saturation[3];
    float contrast[3];
    float inverseGamma[3];
    float gain[3];
    float offset[3];
};

ROCKS_RENDERER_API ColorGradeFactors CombineColorGrades(const ColorGradeRange& range,
                                                        const ColorGradeRange& global) noexcept;
// 네 구간 가운데 기본값이 아닌 것이 있는가다.
ROCKS_RENDERER_API bool HasColorGrades(const PostColorSettings& color) noexcept;

// 그릴 LUT 텍스처들이다. 가중의 합(neutralWeight 포함)은 1이다.
struct GradingLutSelection {
    static constexpr uint32 MaxLuts = 4;

    ColorGradingLut luts[MaxLuts];
    uint32 count = 0;
    float neutralWeight = 1.0f;
};

// 가중이 센 것부터 넷을 고른다(UE GenerateFinalTable). 1 ÷ 512보다 작은 것은 버린다.
ROCKS_RENDERER_API GradingLutSelection SelectGradingLuts(const PostColorSettings& color) noexcept;

} // namespace rocks::render
