#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

// view 하나의 색 보정과 톤 매핑 방식이다(Docs/Design/Renderer 51.8.2절 PP5a — UE 5.8
// FPostProcessSettings Temperature*·White*·Color*·TonemappingMethod·ColorGradingLUT, 기본값은
// Engine/Private/Scene.cpp). filmic 곡선 값은 PostSettings의 film* 필드다.
//
// 사용 예(노을처럼 따뜻하게, 어두운 부분은 파랗게):
//   render::PostSettings post;
//   post.color.whiteTemperature = 8000.0f;
//   post.color.shadows.gain[2] = 1.2f;
//   render::BlendColorGradingLut(post.color, sunsetLut, 0.5f);   // LUT 텍스처를 반만 섞는다
//   desc.post = post;
namespace rocks::render {

// whiteTemperature의 뜻이다(UE ETemperatureMethod).
enum class TemperatureMethod : uint8 {
    // 장면 조명의 색온도다. 그 색온도의 빛을 흰색으로 만든다(값이 클수록 화면이 따뜻하다).
    WhiteBalance = 0,
    // 화면을 그 색온도로 물들인다(값이 작을수록 따뜻하다).
    ColorTemperature = 1
};

inline constexpr uint8 LastTemperatureMethod =
    static_cast<uint8>(TemperatureMethod::ColorTemperature);

// 장면 색을 화면 색으로 옮기는 방식이다(UE ETonemappingMethod).
enum class TonemappingMethod : uint8 {
    // PostSettings의 film* 곡선이다.
    Filmic = 0,
    // ACES 표준 출력 변환이다. film* 값·LUT 텍스처·render.color.min 계열은 쓰지 않는다.
    StandardAces = 1
};

inline constexpr uint8 LastTonemappingMethod = static_cast<uint8>(TonemappingMethod::StandardAces);

// 밝기 구간 하나의 색 보정이다. 순서는 채도 → 대비(0.18 기준) → gamma → gain → offset이고, 값은
// rgb와 모두에 거는 넷째 값이다(offset만 더하고 나머지는 곱한다).
struct ColorGradeRange {
    float saturation[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float contrast[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float gamma[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float gain[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    float offset[4] = {0.0f, 0.0f, 0.0f, 0.0f};

    bool operator==(const ColorGradeRange&) const noexcept = default;
};

// 섞을 LUT 텍스처 하나다. 폭 = 높이²인 펼친 LUT(보통 256 × 16)이고 sRGB 형식이 아니어야 한다.
struct ColorGradingLut {
    RenderTextureRef texture;
    float weight = 0.0f;

    bool operator==(const ColorGradingLut&) const noexcept = default;
};

struct PostColorSettings {
    static constexpr uint32 MaxGradingLuts = 8;
    static constexpr float DefaultWhiteTemperature = 6500.0f;

    // 흰색 균형이다: 색온도(K)와, 색온도와 수직인 치우침([−1, 1])이다. WhiteBalance에서 양수면
    // 화면이 자홍, 음수면 초록으로 기운다.
    TemperatureMethod temperatureMethod = TemperatureMethod::WhiteBalance;
    float whiteTemperature = DefaultWhiteTemperature;
    float whiteTint = 0.0f;
    // 전체 보정과, 거기에 곱하는(offset은 더하는) 어두운·중간·밝은 구간의 보정이다.
    ColorGradeRange global;
    ColorGradeRange shadows;
    ColorGradeRange midtones;
    ColorGradeRange highlights;
    // 어두운 구간이 끝나는 휘도와 밝은 구간이 시작·끝나는 휘도(노출 뒤 선형)다.
    float shadowsMax = 0.09f;
    float highlightsMin = 0.5f;
    float highlightsMax = 1.0f;
    TonemappingMethod tonemappingMethod = TonemappingMethod::Filmic;
    // 섞을 LUT 텍스처와 LUT를 쓰지 않는 색의 가중이다. BlendColorGradingLut로 채운다.
    ColorGradingLut gradingLuts[MaxGradingLuts];
    uint32 gradingLutCount = 0;
    float neutralLutWeight = 1.0f;

    bool operator==(const PostColorSettings&) const noexcept = default;
};

// 지금 LUT 목록에 texture를 weight([0, 1])만큼 섞는다(UE FFinalPostProcessSettings::LerpTo). 앞서
// 넣은 가중은 1 − weight배가 되고 254 ÷ 255보다 크면 texture만 남는다. 빈 texture는 LUT를 쓰지 않는
// 색이다. 자리가 없으면 가중이 가장 작은 것을 버린다.
ROCKS_RENDERDATA_API void BlendColorGradingLut(PostColorSettings& settings,
                                               RenderTextureRef texture, float weight) noexcept;

} // namespace rocks::render
