#pragma once

#include <Base/Types.h>
#include <RenderData/RenderIds.h>

// view 하나의 렌즈·필름 효과 값이다(Docs/Design/Renderer 51.7.2절 PP4 — UE 5.8 FPostProcessSettings
// SceneColorTint·SceneFringe*·BloomDirtMask*·Vignette*·FilmGrain*·LensFlare*, 기본값은
// Engine/Private/Scene.cpp). 색은 선형 RGB다.
//
// 사용 예(가장자리로 갈수록 번지는 색과 거친 필름):
//   render::PostSettings post;
//   post.lens.fringeIntensity = 2.0f;
//   post.lens.fringeStartOffset = 0.3f;
//   post.lens.filmGrainIntensity = 0.4f;
//   desc.post = post;
namespace rocks::render {

// vignette 모양이다(UE EVignetteType). 세기는 PostSettings::vignetteIntensity다.
enum class VignetteType : uint8 {
    // 렌즈의 cos⁴ 법칙이다. 세기가 클수록 빨리 어두워진다.
    CosineFourthLaw = 0,
    // vignetteTexture의 r로 어둡게 한다.
    Texture = 1,
    // 크기와 부드러움을 정하는 타원이다.
    Oval = 2
};

inline constexpr uint8 LastVignetteType = static_cast<uint8>(VignetteType::Oval);

// lens flare 상 하나다. 색은 전체 tint에 곱하고, position은 화면 가운데를 지나는 줄에서의 자리와
// 크기다(0.5 = 가운데 점, 0·1 = 화면만 한 상, 0.5보다 작으면 뒤집힌다).
struct LensFlareTint {
    float color[3] = {1.0f, 1.0f, 1.0f};
    float position = 0.5f;

    bool operator==(const LensFlareTint&) const noexcept = default;
};

struct PostLensSettings {
    static constexpr uint32 LensFlareCount = 8;

    // 장면 색에 곱한다(bloom에는 곱하지 않는다).
    float sceneColorTint[3] = {1.0f, 1.0f, 1.0f};
    // 색수차의 세기(화면 %, 0이면 끔)와 화면 가운데에서 이만큼(0–1) 떨어진 곳부터 시작하는
    // 거리다.
    float fringeIntensity = 0.0f;
    float fringeStartOffset = 0.0f;
    // 렌즈의 먼지다: bloom이 있는 곳에서 이 텍스처가 드러난다. 텍스처가 비었거나 세기가 0이면 끔.
    RenderTextureRef bloomDirtMask;
    float bloomDirtMaskIntensity = 0.0f;
    float bloomDirtMaskTint[3] = {0.5f, 0.5f, 0.5f};
    // vignette의 모양·가운데(화면 UV, y는 위가 1)·가장자리 색이다. 크기는 Texture·Oval, 부드러움은
    // Oval만 쓴다.
    VignetteType vignetteType = VignetteType::CosineFourthLaw;
    float vignetteCenter[2] = {0.5f, 0.5f};
    float vignetteColor[3] = {0.0f, 0.0f, 0.0f};
    float vignetteSize[2] = {1.0f, 1.0f};
    float vignetteSoftness = 5.0f;
    RenderTextureRef vignetteTexture;
    // film grain의 전체 세기(0이면 끔)와 어두운·중간·밝은 부분의 배율이다.
    float filmGrainIntensity = 0.0f;
    float filmGrainIntensityShadows = 1.0f;
    float filmGrainIntensityMidtones = 1.0f;
    float filmGrainIntensityHighlights = 1.0f;
    // 어두운 부분이 끝나는 휘도와 밝은 부분이 시작·끝나는 휘도(노출 뒤 선형)다.
    float filmGrainShadowsMax = 0.09f;
    float filmGrainHighlightsMin = 0.5f;
    float filmGrainHighlightsMax = 1.0f;
    // grain 하나의 크기 배율이다(1이면 폭 1920 화면에서 texel 하나가 픽셀 하나).
    float filmGrainScale[2] = {1.0f, 1.0f};
    // 이어 붙일 수 있는 grain 텍스처다. 비었으면 엔진의 내장 grain이다.
    RenderTextureRef filmGrainTexture;
    // lens flare의 세기(0이면 끔)·전체 색·상 여덟 개다.
    float lensFlareIntensity = 0.0f;
    float lensFlareTint[3] = {1.0f, 1.0f, 1.0f};
    LensFlareTint lensFlareTints[LensFlareCount] = {
        {{1.0f, 0.8f, 0.4f}, 0.6f},  {{1.0f, 1.0f, 0.6f}, 0.53f}, {{0.8f, 0.8f, 1.0f}, 0.46f},
        {{0.5f, 1.0f, 0.4f}, 0.39f}, {{0.5f, 0.8f, 1.0f}, 0.31f}, {{0.9f, 1.0f, 0.8f}, 0.27f},
        {{1.0f, 0.8f, 0.4f}, 0.22f}, {{0.9f, 0.7f, 0.7f}, 0.15f}};
    // 보케 크기(화면 폭 %)와, 이보다 어두운 곳은 상을 만들지 않는 문턱(노출 전 배율을 곱한 장면
    // 색의 r + g + b)이다.
    float lensFlareBokehSize = 3.0f;
    float lensFlareThreshold = 8.0f;
    // 보케 모양이다. 비었으면 엔진의 내장 원이다.
    RenderTextureRef lensFlareBokehShape;
};

} // namespace rocks::render
