#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <RenderData/PostSettings.h>
#include <Renderer/AmbientOcclusion.h>

// Deferred GTAO(ground truth ambient occlusion)의 상수·CPU 참조다(Docs/Design/Renderer 30.4절
// RS7c3, UE 5.8 PostProcessAmbientOcclusion.usf GTAOCombinedCS·GTAOSpatialFilterCS·GTAOUpsamplePS).
// 셰이더 /Engine/Private/AmbientOcclusion/GroundTruthOcclusion.rsf와 같은 순서로 float 계산한다.
//
// 예: 계획(AmbientOcclusionPlan::gtao)이 참인 view는 ComputeGtaoParameters로 상수를 만들고
// Combined → 공간 필터 → upsample 순서로 dispatch한다. 시험은 같은 상수와 깊이·HZB 이미지로
// ComputeGtaoCombinedReference 등을 불러 GPU 결과와 대조한다.
namespace rocks::render {

// UE 기본 CVar 값이다(PAO:104–162, CL:31–53): 방향 수(r.GTAO.NumAngles — [1, 16]으로 자름),
// ThicknessBlend, FalloffEnd(cm)·FalloffStartRatio(상한 0.999), Thickness 상한 0.99.
inline constexpr float GtaoAngleCount = 2.0f;
inline constexpr float GtaoMinAngleCount = 1.0f;
inline constexpr float GtaoMaxAngleCount = 16.0f;
inline constexpr float GtaoThicknessBlend = 0.5f;
inline constexpr float GtaoMaxThickness = 0.99f;
inline constexpr float GtaoFalloffEnd = 200.0f;
inline constexpr float GtaoFalloffStartRatio = 0.5f;
inline constexpr float GtaoMaxFalloffStartRatio = 0.999f;
// 공간 필터 창(r.GTAO.FilterWidth 5 — −2..2)이다.
inline constexpr int32 GtaoFilterMin = -2;
inline constexpr int32 GtaoFilterMax = 2;
// 셰이더 품질마다 탭 수·시작 mip과 화면 반경 상한(픽셀, PAOS:702–727)이다.
inline constexpr uint32 GtaoTapCounts[AmbientOcclusionShaderQualityCount] = {4, 6, 8, 12, 20};
inline constexpr uint32 GtaoBiasMipLevels[AmbientOcclusionShaderQualityCount] = {2, 1, 0, 0, 0};
inline constexpr float GtaoMaxPixelScreenRadius = 256.0f;
// 프레임 회전(도 — UE는 × π ÷ 360으로 반각)·offset 표(PAO:442–443)다.
inline constexpr uint32 GtaoRotationCount = 6;
inline constexpr uint32 GtaoOffsetCount = 4;
inline constexpr float GtaoRotationDegrees[GtaoRotationCount] = {60.0f,  300.0f, 180.0f,
                                                                 240.0f, 120.0f, 0.0f};
inline constexpr float GtaoTemporalOffsets[GtaoOffsetCount] = {0.1f, 0.6f, 0.35f, 0.85f};
inline constexpr float GtaoTemporalOffsetScale = 0.25f;
// 픽셀 UV에 더하는 텍셀 비율(UE QuarterOffset — 1 ÷ extent × 0.125)이다.
inline constexpr float GtaoQuarterOffset = 0.125f;
// 방향마다 offset 걸음(UE frac(Offset + 0.617))이다.
inline constexpr float GtaoAngleOffsetStep = 0.617f;
// 무작위 y 뒤집기 기준(UE GetRandomVector 16384 − y)과 IGN 계수(UE InterleavedGradientNoise)다.
inline constexpr uint32 GtaoRandomFlipY = 16384;
inline constexpr float GtaoNoiseScale = 52.9829189f;
inline constexpr float GtaoNoiseX = 0.06711056f;
inline constexpr float GtaoNoiseY = 0.00583715f;
// 길이 제곱·투영 법선 길이의 0 방지 값(UE 0.0001·0.000001)이다.
inline constexpr float GtaoLengthEpsilon = 0.0001f;
inline constexpr float GtaoProjectedNormalEpsilon = 0.000001f;
// 공간 필터 device Z 가중 배율(UE SpatialFilterWeight 20000)과 Power 배율(UE × 0.5)이다.
inline constexpr float GtaoSpatialDepthWeight = 20000.0f;
inline constexpr float GtaoPowerScale = 0.5f;
// upsample 대각 표본 offset(입력 texel 비율 — UE 0.25)이다.
inline constexpr float GtaoUpsampleOffset = 0.25f;
// rsqrtFast의 magic 상수(UE FastMathThirdParty.ush:42–47)와 acosFast 다항식 계수(108–114)다.
inline constexpr uint32 GtaoRsqrtMagic = 0x5f3759dfu;
inline constexpr float GtaoAcosCoefficient = -0.156583f;

// GTAO pass 상수다(UE GTAOParams[5]와 GTAO가 쓰는 ScreenSpaceAOParams 칸, 화면 → view, HZB 변환,
// 사각형 — Combined·공간 필터·upsample이 같이 쓴다).
struct GtaoParameters {
    // [0]: cos·sin(프레임 회전 반각), 무작위 offset 더함, 프레임 offset(시간 필터 — RS7c3b)이다.
    float temporalCos = 1.0f;
    float temporalSin = 0.0f;
    float temporalOffset = 0.0f;
    float frameTemporalOffset = 0.0f;
    // [1]: 프레임 번호, Thickness(clamp(1 − blend², 0, 0.99))다.
    float frame = 0.0f;
    float thickness = 0.0f;
    // [3]: FalloffStart·End·Scale·Bias다(Combined는 End만 쓴다).
    float falloffStart = 0.0f;
    float falloffEnd = 0.0f;
    float falloffScale = 0.0f;
    float falloffBias = 0.0f;
    // [4]: 시간 blend 가중(UE는 자르지 않은 설정값), 방향 수, sin·cos(π ÷ 방향 수)다.
    float temporalBlendWeight = 0.0f;
    float angles = 0.0f;
    float sinDeltaAngle = 0.0f;
    float cosDeltaAngle = 1.0f;
    // ScreenSpaceAOParams: Power([0].x), Intensity([0].w), InvTanHalfFov([3].w), fade 곱·더함
    // ([4].xy), fade 거리([4].w)다.
    float power = 0.0f;
    float intensity = 0.0f;
    float invTanHalfFov = 1.0f;
    float fadeMul = 0.0f;
    float fadeAdd = 0.0f;
    float fadeDistance = 0.0f;
    // 화면 UV → view(UE View.ScreenToViewSpace — x·y 배율, x·y 더함)다.
    Vec4 screenToView;
    // 1 ÷ 장면 extent(UE AOSceneViewport_ExtentInverse·View.BufferSizeAndInvSize.zw)와 장면 extent
    // y(FOVScale)다.
    Vec2 invBufferSize;
    float bufferHeight = 0.0f;
    // 장면 UV → HZB UV 배율(UE GetHZBParametersForAO GTAO 갈래)이다. HZB UV = (장면 UV − 사각형 min
    // × invBufferSize) × hzbScale다(Rocks HZB mip 0은 사각형 min에서 시작 — UE는 더함 0이라 사각형
    // min이 0이 아닌 view에서 어긋난다, 30.4절 개정 126).
    Vec2 hzbScale;
    // 장면 사각형(min, 크기)이다.
    IntVec2 rectMin;
    IntVec2 rectSize;
    uint32 shaderQuality = 0;
};

// pass 상수를 만든다(UE GetGTAOShaderParameters·GetSSAOShaderParameters — float 계산). view는
// SSAO와 같은 입력(viewToClip에서 tan(반 FOV)), bufferSize는 장면 extent, frameIndex는
// ViewDesc::frameIndex (UE ViewState 프레임 번호)다.
ROCKS_RENDERER_API GtaoParameters ComputeGtaoParameters(const PostSettings& post,
                                                        const AmbientOcclusionViewInputs& view,
                                                        uint32 shaderQuality, IntVec2 bufferSize,
                                                        uint32 frameIndex) noexcept;

// UE rsqrtFast(bit 식 — 근사)와 acosFast(다항식)다.
ROCKS_RENDERER_API float GtaoRsqrtFast(float value) noexcept;
ROCKS_RENDERER_API float GtaoAcosFast(float value) noexcept;

// 픽셀 (x, y)의 무작위 방향(xy — 프레임 회전 적용)과 걸음 offset(z)이다(UE GetRandomVector).
ROCKS_RENDERER_API Vec3 GtaoRandomVector(const GtaoParameters& parameters, uint32 x,
                                         uint32 y) noexcept;

// 장면 UV·view 깊이 → view 위치다(UE ScreenToViewPos — 원근).
ROCKS_RENDERER_API Vec3 GtaoScreenToView(const GtaoParameters& parameters, Vec2 uv,
                                         float sceneDepth) noexcept;

// inner integral이다(UE ComputeInnerIntegral — angles는 horizon 탐색 결과(라디안), screenDir은
// 화면 방향, viewDir·normal은 view 공간).
ROCKS_RENDERER_API float GtaoInnerIntegral(Vec2 angles, Vec2 screenDir, Vec3 viewDir,
                                           Vec3 normal) noexcept;

// Combined pass다(UE GTAOCombinedCS — 깊이 법선, HZB horizon 탐색, 페이드). out은 장면 extent
// texel마다 AO(RGBA8 저장처럼 saturate, 사각형 밖은 건드리지 않음), uncertain은 texel마다 1(point
// 표본·mip이 경계 AmbientOcclusionTieTolerance 안)·0이다. 두 span은 extent 크기여야 한다(작으면
// 거짓). inputs는 sceneDepth·hzb·invDeviceZToWorldZ만 쓴다.
ROCKS_RENDERER_API bool ComputeGtaoCombinedReference(const AmbientOcclusionReferenceInputs& inputs,
                                                     const GtaoParameters& parameters,
                                                     IntVec2 extent, Span<float> out,
                                                     Span<uint8> uncertain) noexcept;

// 공간 필터 pass다(UE GTAOSpatialFilterCS — 5×5 device Z 양방향 가중, π/2, Power·세기). combined는
// Combined 출력(장면 extent), 장면 사각형 밖 이웃은 AO·깊이 0이다(UE는 텍스처 밖만 Load 0이고
// 사각형 밖 텍스처 안은 쓰지 않은 값을 읽는다 — Rocks는 사각형으로 정한다, 사각형 = extent면 같다).
// out은 사각형 안만 쓴다(RGBA8 저장처럼 saturate). 이웃의 uncertain을 옮긴다(combinedUncertain이
// 비어 있으면 옮기지 않는다). inputs.sceneDepth는 extent 크기여야 한다.
ROCKS_RENDERER_API bool
ComputeGtaoSpatialFilterReference(const AmbientOcclusionReferenceInputs& inputs,
                                  const GtaoParameters& parameters, Span<const float> combined,
                                  Span<const uint8> combinedUncertain, IntVec2 extent,
                                  Span<float> out, Span<uint8> uncertain) noexcept;

// upsample pass다(UE GTAOUpsamplePS — ± 0.25 texel 대각 bilinear 넷의 min, 각 표본 saturate).
// input은 앞 출력(장면 extent)이고 표본 texel은 장면 사각형으로 자른다(UE clamp sampler — 사각형 =
// extent면 같다). out은 사각형 안만 쓴다. 표본 네 개가 덮는 texel(3×3)의 uncertain을 옮긴다.
ROCKS_RENDERER_API bool ComputeGtaoUpsampleReference(const GtaoParameters& parameters,
                                                     Span<const float> input,
                                                     Span<const uint8> inputUncertain,
                                                     IntVec2 extent, Span<float> out,
                                                     Span<uint8> uncertain) noexcept;

} // namespace rocks::render
