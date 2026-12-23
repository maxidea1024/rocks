#pragma once

#include <Base/Types.h>
#include <RenderGraph/Parameters/GraphTextureParameter.h>
#include <RenderGraph/Parameters/GraphTextureUavParameter.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <ShaderCore/ShaderResourceTypes.h>

// temporal super resolution pass의 상수와 자원이다(Docs/Design/Renderer 54.2절 TS2). 셰이더는
// /Engine/Private/PostProcess/SuperResolution/이다. 한 pass가 쓴 텍스처(…Target)를 다음 pass가
// 같은 이름(Target 없이)으로 읽는다. 순열이 쓰지 않는 멤버는 비워 둔다.
//
// 사용 예(어댑터가 pass마다 채운다):
//   auto* parameters = graph.AllocateParameters<render::SuperResolutionDilateVelocityParameters>();
//   UpscalerRead(parameters->sceneDepth, inputs.depth);
//   parameters->tsrClosestDepthTarget.view = closestDepthWrite;
namespace rocks::render {

// 모든 pass가 읽는 상수다. 텍스처 크기는 화소, 이동은 view UV의 이전 − 현재다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolution")
struct alignas(16) SuperResolutionConstants {
    // 현재 jitter 없는 clip → 이전 clip(행 벡터 p·M)과, 카메라 이동을 뺀 같은 행렬이다.
    shader::ShaderFloat4x4 tsrClipToPrevClip;
    shader::ShaderFloat4x4 tsrRotationalClipToPrevClip;
    // 현재 clip → 되살릴 프레임의 clip이다(54.4절 4항).
    shader::ShaderFloat4x4 tsrClipToResurrectedClip;
    // 장면 텍스처 안 view min과 render 크기다.
    shader::ShaderInt4 tsrInputRect;
    // 이력 크기와 출력 크기다.
    shader::ShaderInt4 tsrHistorySize;
    // render 크기와 그 역수다.
    shader::ShaderFloat4 tsrRenderSize;
    // 이전 guide의 유효 크기(xy)와 텍스처 크기·역수다.
    shader::ShaderFloat4 tsrPreviousGuide;
    shader::ShaderFloat4 tsrPreviousGuideExtent;
    // 이전 이력 크기와 역수다.
    shader::ShaderFloat4 tsrPreviousHistory;
    // 되살릴 guide의 유효 크기(xy)·그 이력의 preExposure 보정(z), guide 텍스처와 이력의
    // 크기·역수다.
    shader::ShaderFloat4 tsrResurrectedGuide;
    shader::ShaderFloat4 tsrResurrectedGuideExtent;
    shader::ShaderFloat4 tsrResurrectedHistory;
    // 투영 행렬의 깊이 성분이다: device Z = (x · 깊이 + y) ÷ (z · 깊이 + w).
    shader::ShaderFloat4 tsrDepth;
    // 깊이 1에서 화면 절반의 폭·높이(직교는 절반 크기 cm), 깊이 1에서 화소 반지름, 직교인가(0·1)다.
    shader::ShaderFloat4 tsrViewPlane;
    // jitter(render 화소), 이력 폭 ÷ render 폭, 비교할 색의 노출 배율이다.
    shader::ShaderFloat4 tsrJitterScale;
    // 이론 섞기 비율, hysteresis, 이력 표본 수, 이력 preExposure 보정이다.
    shader::ShaderFloat4 tsrBlend;
    // 버림·속도의 유효도 상한 비율, 속도 상한의 역수, 재투영 경계를 나누는 이동 차(render 화소)의
    // 제곱이다.
    shader::ShaderFloat4 tsrClamp;
    // 시차 속도 문턱의 역수, 변화 횟수 문턱(보통, 가는 물체), 0이다.
    shader::ShaderFloat4 tsrFlicker;
    // 가는 물체 판정이다(54.5절): 깊이 문턱의 배수, 푸는 정도의 배수, 밝기 선의 대비 문턱(0이면
    // 보지 않는다), 밝기 선을 푸는 정도.
    shader::ShaderFloat4 tsrThin0;
    // 밝기 선을 잊는 확률(가는 물체 밖·안), 반투명 몫의 문턱(0이면 이력에 남기지 않는다), 0이다.
    shader::ShaderFloat4 tsrThin1;
    // 렌즈 왜곡 LUT의 폭·높이다(54.8절): 이번 프레임(xy)과 앞 프레임(zw), 되살린 프레임(xy).
    // 왜곡하지 않은 프레임은 1이다.
    shader::ShaderFloat4 tsrLensSizes;
    shader::ShaderFloat4 tsrLensResurrected;
    // SUPER_RESOLUTION_FLAG_* bit, 프레임 번호 mod 8, 공간 AA 탐색 화소 수, 프레임 번호다.
    shader::ShaderUint4 tsrFlags;
};

// 장면 깊이·velocity에서 가까운 표면의 이동을 뽑는 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionDilateVelocityResources")
struct alignas(16) SuperResolutionDilateVelocityParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneVelocity;
    // 가장 가까운 표면의 이전 device Z(음수면 화소 애니메이션)와 현재 device Z다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat2, shader::ShaderImageRg32f>>
        tsrClosestDepthTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        tsrReprojectionTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrDilateMaskTarget;
    // 이전 자리에 흩뿌린 가림 표면(atomic)이다. 직교 투영은 폭이 두 배다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        tsrOccluderTarget;
    // FIELD 순열에서만 쓴다(54.4절 3항). 가는 물체 판정도 경계를 읽으므로 이 순열을 쓴다.
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        tsrJacobianTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        tsrBoundaryTarget;
};

// 이전 guide를 옮기고 새로 드러난 화소를 찾는 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionDecimateHistoryResources")
struct alignas(16) SuperResolutionDecimateHistoryParameters {
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrReprojection;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> tsrClosestDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDilateMask;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrOccluder;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrPreviousGuideColor;
    // ALPHA 순열에서만 쓴다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrPreviousGuideUncertainty;
    // FLICKER 순열에서만 쓴다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrPreviousFlicker;
    // RESURRECTION 순열에서만 쓴다(불확실도는 ALPHA도 켜졌을 때).
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrResurrectedGuideColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrResurrectedGuideUncertainty;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrGuideTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrDecimateMaskTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<uint32, shader::ShaderImageR32ui>>
        tsrFilledReprojectionTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrGuideUncertaintyTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrFlickerTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrMovedResurrectedGuideTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrMovedResurrectedUncertaintyTarget;
};

// 가는 물체 판정 CS의 자원이다(54.5절).
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionDetectThinGeometryResources")
struct alignas(16) SuperResolutionDetectThinGeometryParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> sceneDepth;
    // Forward+에는 없다. 검정을 묶고 표지를 끈다.
    GraphTextureParameter<shader::ShaderTexture2D<>> gbufferB;
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    // 합성하지 않은 반투명(rgb 색, a 투과)이다. 없으면 검정을 묶고 표지를 끈다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrTranslucency;
    // 반투명을 그리기 전 장면 색이다. 반투명이 없으면 sceneColor와 같다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrOpaqueColor;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrReprojection;
    // 가까운 표면이 있는 이웃만 읽는다.
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrBoundary;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDilateMask;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDecimateMask;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrPreviousCoverage;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrThinGeometryTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrCoverageHistoryTarget;
};

// 깜박임 판정 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionMeasureFlickerResources")
struct alignas(16) SuperResolutionMeasureFlickerParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    // 합성하지 않은 반투명(rgb 색, a 투과)이다. 없으면 검정을 묶고 표지를 끈다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrTranslucency;
    // 반투명을 그리기 전 장면 색이다. 반투명이 없으면 sceneColor와 같다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrOpaqueColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDilateMask;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDecimateMask;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrReprojectedFlicker;
    // THIN 순열에서만 쓴다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrThinGeometry;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR16f>>
        tsrFlickerErrorTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrFlickerHistoryTarget;
};

// 음영 비교 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionRejectShadingResources")
struct alignas(16) SuperResolutionRejectShadingParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    // 합성하지 않은 반투명(rgb 색, a 투과)이다. 없으면 검정을 묶고 표지를 끈다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrTranslucency;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDecimateMask;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrReprojectedGuide;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrReprojectedGuideUncertainty;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrFlickerError;
    // RESURRECTION 순열에서만 쓴다(불확실도는 ALPHA도 켜졌을 때).
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrMovedResurrectedGuide;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrMovedResurrectedUncertainty;
    // THIN 순열에서만 쓴다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrThinGeometry;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrRejectionTarget;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrGuideHistoryTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrGuideHistoryUncertaintyTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrEdgeLumaTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrEdgeMaskTarget;
};

// 공간 AA CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionSpatialAntiAliasingResources")
struct alignas(16) SuperResolutionSpatialAntiAliasingParameters {
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrEdgeLuma;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrEdgeMask;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba8>>
        tsrEdgeOffsetTarget;
};

// 이력 갱신 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionUpdateHistoryResources")
struct alignas(16) SuperResolutionUpdateHistoryParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    // 합성하지 않은 반투명(rgb 색, a 투과)이다. 없으면 검정을 묶고 표지를 끈다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrTranslucency;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrFilledReprojection;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrRejection;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrEdgeOffset;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrPreviousHistoryColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrPreviousHistoryValidity;
    // 재투영 field다. FIELD 표지가 꺼지면 읽지 않는다(같은 형식의 벡터 텍스처를 묶어 둔다).
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrJacobian;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrBoundary;
    // 되살린 이력이다. RESURRECTION 표지가 꺼지면 읽지 않는다.
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> tsrClosestDepth;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrResurrectedHistoryColor;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrResurrectedHistoryValidity;
    // 렌즈 왜곡 LUT(이번·앞·되살린 프레임)다. 왜곡하지 않은 프레임은 검정이고, LENS 표지가 꺼지면
    // 읽지 않는다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrLensLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrPreviousLensLut;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrResurrectedLensLut;
    // ALPHA가 꺼진 순열의 이력 색이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat3, shader::ShaderImageR11g11b10f>>
        tsrHistoryColorTarget;
    // ALPHA 순열의 이력 색이다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrHistoryColorAlphaTarget;
    GraphTextureUavParameter<shader::ShaderRWTexture2D<float, shader::ShaderImageR8>>
        tsrHistoryValidityTarget;
    // WRITE_OUTPUT 순열에서만 쓴다.
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrOutputTarget;
};

// 가시화 CS의 상수다(54.9절). row0–3은 Overview의 왼쪽 위부터 네 칸씩 칸이 보이는 값
// (SUPER_RESOLUTION_VIEW_*)이다. frame은 화면 전체가 보이는 값(−1이면 Overview),
// SUPER_RESOLUTION_VIEW_HAS_* bit, 칸 폭·높이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionVisualize", RootConstants)
struct alignas(16) SuperResolutionVisualizeConstants {
    shader::ShaderInt4 row0;
    shader::ShaderInt4 row1;
    shader::ShaderInt4 row2;
    shader::ShaderInt4 row3;
    shader::ShaderInt4 frame;
};

// 가시화 CS의 자원이다. FLICKER 순열은 앞의 다섯만, 나머지는 그 뒤만 읽는다(tsrOutput·tsrLensLut는
// 둘 다).
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionVisualizeResources")
struct alignas(16) SuperResolutionVisualizeParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> sceneColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrTranslucency;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrOpaqueColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDilateMask;
    // 이번 프레임이 쓴 깜박임 이력이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrFlickerHistory;
    // 업스케일러가 화면에 내보낼 색이다.
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrOutput;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrLensLut;
    GraphTextureParameter<shader::ShaderTexture2D<shader::ShaderFloat2>> tsrClosestDepth;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrFilledReprojection;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrJacobian;
    GraphTextureParameter<shader::ShaderTexture2D<uint32>> tsrBoundary;
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrThinGeometry;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrDecimateMask;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrRejection;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrEdgeOffset;
    // 이번 프레임이 쓴 유효도다.
    GraphTextureParameter<shader::ShaderTexture2D<float>> tsrHistoryValidity;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrResurrectedHistoryColor;
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrResurrectedLensLut;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrOutputTarget;
};

// 이력을 출력 크기로 줄이는 CS의 자원이다.
ROCKS_SHADER_PARAMETERS(Name = "SuperResolutionResolveHistoryResources")
struct alignas(16) SuperResolutionResolveHistoryParameters {
    GraphTextureParameter<shader::ShaderTexture2D<>> tsrHistoryColor;
    GraphTextureUavParameter<
        shader::ShaderRWTexture2D<shader::ShaderFloat4, shader::ShaderImageRgba16f>>
        tsrOutputTarget;
};

} // namespace rocks::render
