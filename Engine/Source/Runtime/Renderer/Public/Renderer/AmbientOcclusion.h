#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector4.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>

// 화면 AO(UE SSAO — Docs/Design/Renderer 30.4절 RS7c)의 계획·패스 상수와 CPU 참조다. level·셰이더
// 품질은 UE FSSAOHelper(PostProcessAmbientOcclusion.cpp:160–280), 패스 상수는
// GetSSAOShaderParameters(PAO:353–418)·GetHZBParametersForAO(PAO:488–521), 무작위 텍스처는
// SystemTextures.cpp:797–849, 픽셀 식은 PostProcessAmbientOcclusion.usf·Common.ush와 같다. GPU
// 셰이더 /Engine/Private/AmbientOcclusion/*.rsf가 같은 식을 float로 계산하고 렌더러
// AmbientOcclusionGpu가 PlanAmbientOcclusion 결과로 pass를 넣는다. CPU
// 참조(ComputeAmbientOcclusion*Reference)는 시험과 self-test가 GPU 입력(깊이·GBuffer A·HZB·앞 단계
// 결과)으로 단계마다 대조할 때 쓴다.
//
// 사용 예(view 하나):
//   render::AmbientOcclusionPlan plan;
//   if (render::PlanAmbientOcclusion(view.post, view.bufferSize, view.viewRectMin,
//                                    view.renderSize, view.renderPath, plan)) {
//       const auto setup = render::ComputeAmbientOcclusionSetupParameters(
//           view.post, plan.scene, plan.setup[0], plan.scene);
//       const auto final = render::ComputeAmbientOcclusionPassParameters(
//           view.post, viewInputs, plan.shaderQuality, plan.scene, plan.scene, &stepViewport,
//           false, plan.depthBounds, plan.normalFromDepth);
//   }
namespace rocks::render {

// level 상한(UE Min(Ret, 3))과 품질 상한(UE r.AmbientOcclusionMaxQuality 100)이다.
inline constexpr int32 AmbientOcclusionMaxLevels = 3;
// Forward+ level 상한·자동 값(UE ComputeAmbientOcclusionPassCount — forward는 1 level, CVar < 0이면
// 1 — 30.4절 RS7c2)이다.
inline constexpr int32 AmbientOcclusionForwardMaxLevels = 1;
inline constexpr int32 AmbientOcclusionForwardAutomaticLevels = 1;
inline constexpr float AmbientOcclusionMaxQuality = 100.0f;
// 반경 하한(UE AmbientOcclusionRadius ≥ 0.1)이다.
inline constexpr float AmbientOcclusionMinRadius = 0.1f;
// level 문턱(UE QualityPercent > 70·> 35)과 셰이더 품질 문턱(> 75·> 55·> 25·> 5)이다.
inline constexpr float AmbientOcclusionLevelThresholds[2] = {70.0f, 35.0f};
inline constexpr float AmbientOcclusionShaderQualityThresholds[4] = {75.0f, 55.0f, 25.0f, 5.0f};
// 셰이더 품질 수(UE SHADER_QUALITY 0–4)다.
inline constexpr uint32 AmbientOcclusionShaderQualityCount = 5;
// HZB 단계 mip 배율(UE r.AmbientOcclusionMipLevelFactor 0.5 — Clamp(0, 100))이다.
inline constexpr float AmbientOcclusionMipLevelFactor = 0.5f;
// 무작위 텍스처 한 변(UE SSAORandomization 64)과 기저 수(4×4 반복)·반복 한 변이다.
inline constexpr int32 AmbientOcclusionRandomSize = 64;
// 무작위 텍스처 texel byte(RG8)다.
inline constexpr usize AmbientOcclusionRandomTexelBytes = 2;
inline constexpr uint32 AmbientOcclusionRandomBaseCount = 16;
inline constexpr int32 AmbientOcclusionRandomRepeat = 4;
// 무작위 기저 순서(UE SystemTextures.cpp:803 Reorder)다.
inline constexpr uint8 AmbientOcclusionRandomReorder[AmbientOcclusionRandomBaseCount] = {
    0, 11, 7, 3, 10, 4, 15, 12, 6, 8, 1, 14, 13, 2, 9, 5};
// 기저 각 분모(ww = w·π / 16), 길이 식 상수(l = 1 − (sin(1.98 w)·0.5 + 0.5)·0.23)다.
inline constexpr float AmbientOcclusionRandomAngleDivisor = 16.0f;
inline constexpr float AmbientOcclusionRandomLengthFrequency = 1.98f;
inline constexpr float AmbientOcclusionRandomLengthScale = 0.23f;
// setup 깊이 배율(UE Constant_Float16F_Scale 4096 × 32 — fp16 이음매 방지)이다.
inline constexpr float AmbientOcclusionDepthScale = 131072.0f;
inline constexpr float AmbientOcclusionInverseDepthScale = 1.0f / AmbientOcclusionDepthScale;
// setup 알파 상한(half 최대 유한값 — Rocks 차이, 30.4절 개정 121: 하늘 깊이가 backend마다 같은
// 유한값)이다.
inline constexpr float AmbientOcclusionSetupDepthMax = 65504.0f;
// 화면 공간 반경 단위(UE ÷ 400)와 level 반경 보정(UE ÷ 4)·bias 단위(UE ÷ 1000)다.
inline constexpr float AmbientOcclusionScreenRadiusUnits = 400.0f;
inline constexpr float AmbientOcclusionRadiusMipAdjust = 4.0f;
inline constexpr float AmbientOcclusionBiasUnits = 1000.0f;
// TAA 표본 offset 주기와 배율(UE (index mod 8) × (2.48, 7.52))이다.
inline constexpr uint32 AmbientOcclusionTemporalPeriod = 8;
inline constexpr float AmbientOcclusionTemporalStep[2] = {2.48f, 7.52f};
// 0 나눗셈 방지 초기값(UE 0.0001)이다.
inline constexpr float AmbientOcclusionWeightEpsilon = 0.0001f;
// upsample 깊이 가중 배율(UE ComputeDepthSimilarity(…, 0.003))이다.
inline constexpr float AmbientOcclusionUpsampleDepthTweak = 0.003f;
// OPTIMIZATION_O1 법선 배율(0.08 × lerp(깊이, 1000, 월드 공간))이다.
inline constexpr float AmbientOcclusionNormalScale = 0.08f;
inline constexpr float AmbientOcclusionWorldSpaceNormalDepth = 1000.0f;
// quad blur 법선 가중 지수(UE NormalTweak 4)다.
inline constexpr float AmbientOcclusionQuadNormalPower = 4.0f;
// 표본 집합 크기(UE USE_SAMPLESET 1 — 3점, 3 — 6점)다.
inline constexpr uint32 AmbientOcclusionSmallSampleCount = 3;
inline constexpr uint32 AmbientOcclusionLargeSampleCount = 6;
// upsample 표본 수(final UE AO_UPSAMPLE_QUALITY 0 — 4점, step 1 — 9점)다.
inline constexpr uint32 AmbientOcclusionFinalUpsampleTaps = 4;
inline constexpr uint32 AmbientOcclusionStepUpsampleTaps = 9;
// point 표본 위치가 texel 경계에서 이만큼(texel) 안이면 CPU 참조가 그 픽셀을 불확실로 둔다(GPU와
// float 반올림이 달라 다른 texel을 고를 수 있다 — 30.4절 시험).
inline constexpr float AmbientOcclusionTieTolerance = 1.0e-3f;
// 깊이 경계 시험에서 device Z가 하한에서 이만큼 안이면 불확실이다(reversed-Z 먼 깊이의 float 차이).
inline constexpr float AmbientOcclusionDepthBoundsTieTolerance = 1.0e-6f;

// level 수와 셰이더 품질이다.
struct AmbientOcclusionConfig {
    // 0이면 끔, 1–3이다.
    int32 levels = 0;
    // 0–4다.
    uint32 shaderQuality = 0;
};

// 화면 AO가 켜지는가다(UE ShouldRenderScreenSpaceAmbientOcclusion — 세기 > 0, 반경 ≥ 0.1, level 칸
// ≠ 0).
ROCKS_RENDERER_API bool IsAmbientOcclusionEnabled(const PostSettings& post) noexcept;

// level·셰이더 품질이다(품질 q = min(q, 100) — level = 1 + (q > 70) + (q > 35), level 칸 ≥ 0이면 그
// 값, 3 이하. 셰이더 품질 = (q > 75) + (q > 55) + (q > 25) + (q > 5)). 꺼짐 여부는 보지 않는다.
ROCKS_RENDERER_API AmbientOcclusionConfig
ComputeAmbientOcclusionConfig(const PostSettings& post) noexcept;

// 셰이더 품질의 기능이다(UE PAOS:52–77, setup 입력이면 6점).
struct AmbientOcclusionFeatures {
    uint32 sampleCount = 0;
    uint32 steps = 0;
    // quad blur(법선 가중 — UE QUAD_MESSAGE_PASSING_BLUR 2)를 하는가다.
    bool quadBlur = false;
};

ROCKS_RENDERER_API AmbientOcclusionFeatures
AmbientOcclusionQualityFeatures(uint32 shaderQuality, bool setupAsInput) noexcept;

// 표본 집합 offset이다(sampleCount 3 또는 6 — 그 밖은 빈 span).
ROCKS_RENDERER_API Span<const Vec2> AmbientOcclusionSampleOffsets(uint32 sampleCount) noexcept;

// 텍스처 하나의 사각형이다(UE FScreenPassTextureViewport — 크기 extent, 사각형 [rectMin, rectMax)).
struct AmbientOcclusionViewport {
    IntVec2 extent;
    IntVec2 rectMin;
    IntVec2 rectMax;
};

// UE GetDownscaledViewport다: extent = max(1, ⌈extent / d⌉), rectMin = rectMin / d(내림),
// rectMax = ⌈rectMax / d⌉.
ROCKS_RENDERER_API AmbientOcclusionViewport
DownscaleAmbientOcclusionViewport(const AmbientOcclusionViewport& viewport, int32 divisor) noexcept;

// view 하나의 계획이다(UE AddPostProcessingAmbientOcclusion — CL:410–479).
struct AmbientOcclusionPlan {
    AmbientOcclusionConfig config;
    // 장면 viewport(extent = view bufferSize, 사각형 = view 사각형)다.
    AmbientOcclusionViewport scene;
    // setup 사각형이다: [0] ½(level ≥ 2), [1] ¼(level 3).
    AmbientOcclusionViewport setup[2];
    // final이 깊이 경계 시험을 하는가(level 1 — 전체 해상도 ∧ upsample 없음, UE
    // bDepthBoundsTestEnabled)다.
    bool depthBounds = false;
    // final이 법선을 깊이에서 재구성하는가(Forward+ — GBuffer가 없다, UE
    // ReconstructNormalFromDepthBuffer)다.
    bool normalFromDepth = false;
    // GTAO로 그리는가다(Deferred ∧ ambientOcclusionMethod Gtao — UE GetGTAOPassType, 30.4절 RS7c3).
    // 참이면 setup 사각형은 비고 level 수는 켜짐 판단에만 쓴다.
    bool gtao = false;
};

// 계획을 세운다. 꺼짐(IsAmbientOcclusionEnabled 거짓)이거나 크기가 0이면 거짓이다. path가
// ForwardPlus면 level은 min(칸 < 0이면 1, 1)이고(UE forward — 셰이더 품질은 같은 식) 법선은
// 깊이에서 재구성한다(30.4절 RS7c2). Deferred이고 ambientOcclusionMethod가 Gtao면 gtao다(Forward+는
// GTAO가 없다 — RS7c3).
ROCKS_RENDERER_API bool PlanAmbientOcclusion(const PostSettings& post, IntVec2 bufferSize,
                                             IntVec2 viewRectMin, IntVec2 renderSize,
                                             RenderPath path, AmbientOcclusionPlan& out) noexcept;

// setup pass 상수다(UE AddAmbientOcclusionSetupPass — PAO:547–600).
struct AmbientOcclusionSetupParameters {
    // 입력·출력 사각형(min, 크기)이다. 출력 픽셀 p의 입력 UV는 (입력 min + (p + 0.5) × ratio) ×
    // inputExtentInverse다(UE DrawScreenPass 보간).
    IntVec2 inputRectMin;
    IntVec2 inputRectSize;
    IntVec2 outputRectMin;
    IntVec2 outputRectSize;
    // 입력 크기 ÷ 출력 크기(CPU가 계산해 셰이더에 넘긴다 — GPU 나눗셈 근사를 피한다)다.
    Vec2 ratio;
    // 1 / 입력 extent(UE InputExtentInverse)다.
    Vec2 inputExtentInverse;
    // MipThreshold × 출력 extent.x ÷ 장면 extent.x(UE ThresholdInverse)다.
    float thresholdInverse = 0.0f;
    // (장면 사각형 끝 − 0.5) ÷ 장면 extent(UE View.BufferBilinearUVMinMax.zw)다.
    Vec2 bufferUvMax;
};

ROCKS_RENDERER_API AmbientOcclusionSetupParameters ComputeAmbientOcclusionSetupParameters(
    const PostSettings& post, const AmbientOcclusionViewport& input,
    const AmbientOcclusionViewport& output, const AmbientOcclusionViewport& scene) noexcept;

// step·final pass가 view에서 받는 값이다.
struct AmbientOcclusionViewInputs {
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 비율 분모의 view 크기(UE UnscaledViewRect — Rocks outputSize)다.
    IntVec2 unscaledSize;
    // 투영 [0][0](UE GetInvTanHalfFov().X)이다.
    double invTanHalfFov = 1.0;
    // TAA 표본 번호(TAA가 아니면 0 — UE는 view 상태가 TAA일 때만 진행한다)다.
    uint32 temporalSampleIndex = 0;
    // 투영(깊이 경계 시험 값 — UE ViewMatrices.GetViewToClip())이다.
    Mat4d viewToClip;
    // HZB mip 0 크기(HzbSizeFor)다.
    IntVec2 hzbSize;
};

// step·final pass 상수다(UE ScreenSpaceAOParams[5]·HZB 변환·사각형 — 입력과 출력 viewport는 같다:
// step은 setup 사각형, final은 장면 사각형).
struct AmbientOcclusionPassParameters {
    // [0]: Power, Bias ÷ 1000, Intensity — UE [0].x·y·w. 1/AmbientOcclusionDistance([0].z)는 법선
    // 없는 식에만 쓰여 두지 않는다.
    float power = 0.0f;
    float bias = 0.0f;
    float intensity = 0.0f;
    // fade 곱·더함(1/R, −(D − R)/R, R = max(1, FadeRadius) — UE [4].x·y)이다.
    float fadeMul = 0.0f;
    float fadeAdd = 0.0f;
    // [1]: ViewportUVToRandomUV, 반경, 비율이다.
    Vec2 uvToRandom;
    float radius = 0.0f;
    float ratio = 1.0f;
    // [2]: ScaleToFullRes(정수 나눗셈), 월드 공간 반경(0·1), lerp 비율(upsample이면 MipBlend,
    // 아니면 0 — UE ComputeLerpFactor)이다. [2].y(MipThreshold ÷ scale)는 셰이더가 쓰지 않는다.
    float scaleToFullRes = 1.0f;
    float scaleRadiusInWorldSpace = 0.0f;
    float lerpFactor = 0.0f;
    // [3]: TAA offset, InvTanHalfFov다(StaticFraction은 StaticAmbientOcclusionGpu.h가 쓴다).
    Vec2 temporalOffset;
    float invTanHalfFov = 1.0f;
    // 깊이 경계 시험의 device Z 하한(UE DepthFar = min(1, Far.z / Far.w))이다.
    float depthFar = 0.0f;
    // 화면 위치 → HZB UV(UE ScreenPosToHZBUVScaleBias)다.
    Vec2 hzbScale;
    Vec2 hzbBias;
    // pass 사각형(min, 크기)과 upsample 원본 사각형(min, max)이다.
    IntVec2 rectMin;
    IntVec2 rectSize;
    // 1 / pass extent다(픽셀 UV = (pix + 0.5) × 이 값 — CPU가 계산해 넘긴다).
    Vec2 extentInverse;
    IntVec2 downsampledMin;
    IntVec2 downsampledMax;
    uint32 shaderQuality = 0;
    bool setupAsInput = false;
    bool upsample = false;
    bool depthBounds = false;
    // 법선을 깊이에서 재구성한다(final만 — Forward+, 30.4절 RS7c2).
    bool normalFromDepth = false;
};

// step·final pass 상수를 만든다. viewport는 pass 입력이자 출력, downsampled는 upsample 원본(없으면
// nullptr — upsample 아님)이다. normalFromDepth는 계획 값(Forward+ final)이다.
ROCKS_RENDERER_API AmbientOcclusionPassParameters ComputeAmbientOcclusionPassParameters(
    const PostSettings& post, const AmbientOcclusionViewInputs& view, uint32 shaderQuality,
    const AmbientOcclusionViewport& viewport, const AmbientOcclusionViewport& scene,
    const AmbientOcclusionViewport* downsampled, bool setupAsInput, bool depthBounds,
    bool normalFromDepth) noexcept;

// 무작위 기저 16개(UE 순서 — RG8 byte, (cos ww, sin ww) × l의 Quantize8SignedByte)를 만든다.
ROCKS_RENDERER_API void
    ComputeAmbientOcclusionRandomBases(uint8 (&out)[AmbientOcclusionRandomBaseCount][2]) noexcept;

// 64×64 RG8 무작위 텍스처(texel (x, y)는 기저 (x mod 4) + 4 (y mod 4))를 채운다. out은 64 × 64 × 2
// byte다(작으면 아무것도 하지 않고 거짓).
ROCKS_RENDERER_API bool FillAmbientOcclusionRandomTexture(Span<uint8> out) noexcept;

// CPU 참조 입력 이미지다(행 우선, texel마다 channels개 float — unorm은 [0, 1], half는 풀어서).
struct AmbientOcclusionImage {
    const float* texels = nullptr;
    IntVec2 size;
    uint32 channels = 0;
};

// CPU 참조가 view에서 받는 입력이다.
struct AmbientOcclusionReferenceInputs {
    // 장면 깊이(device Z — reversed-Z, channels 1, 장면 extent)다.
    AmbientOcclusionImage sceneDepth;
    // GBuffer A(법선 × 0.5 + 0.5, channels ≥ 3, 장면 extent)다. normalFromDepth pass는 읽지 않는다.
    AmbientOcclusionImage gbufferA;
    // furthest HZB mip 사슬(channels 1)이다.
    Span<const AmbientOcclusionImage> hzb;
    // 무작위 텍스처(64×64, channels 2 — byte ÷ 255)다.
    AmbientOcclusionImage random;
    // device Z → view 깊이 변환(ComputeInvDeviceZToWorldZTransform)이다.
    Vec4 invDeviceZToWorldZ;
    // translated world → view 3×3(p·M 행 우선, 행 i의 열 j = m[i][j])이다.
    float translatedWorldToView[3][3] = {};
    // 깊이 재구성 법선의 화면 → translated world 변환이다(View 상수 float 그대로 — clip →
    // translated world 4×4(p·M 행 우선), invRenderSize, viewRectMin). normalFromDepth pass만 쓴다.
    float clipToTranslatedWorld[4][4] = {};
    Vec2 invRenderSize;
    Vec2 viewRectMin;
};

// 픽셀 하나의 깊이 재구성 법선(translated world, 정규화 안 함)이다(UE
// ReconstructNormalFromDepthBuffer — PAOC:76–95). 가운데와 ±x·±y 이웃 device Z(장면 extent로
// 자름)에서 TakeSmallerAbsDelta로 고른 차분으로 Mid·Right·Down 점을 만들어 cross(Right − Mid, Down
// − Mid)를 낸다. 점은 ndc =
// ((sv − viewRectMin) × invRenderSize) × (2, −2) + (−1, 1), (ndc, z, 1) × clipToTranslatedWorld ÷
// w다(sv = 픽셀 + 0.5).
ROCKS_RENDERER_API void
ReconstructAmbientOcclusionNormal(const AmbientOcclusionReferenceInputs& inputs, IntVec2 pixel,
                                  float (&out)[3]) noexcept;

// setup pass 하나를 계산한다(UE MainSetupPS). out은 출력 extent texel마다 RGBA(사각형 밖은 건드리지
// 않음), uncertain은 texel마다 1(point 표본이 texel 경계 AmbientOcclusionTieTolerance 안 — 정확히
// 정수인 좌표와 경계 양쪽이 clamp로 같은 texel인 좌표는 제외)·0이다. 두 span은 출력 extent 크기여야
// 한다(작으면 아무것도 하지 않고 거짓).
ROCKS_RENDERER_API bool
ComputeAmbientOcclusionSetupReference(const AmbientOcclusionReferenceInputs& inputs,
                                      const AmbientOcclusionSetupParameters& parameters,
                                      IntVec2 outputExtent, Span<Vec4> out,
                                      Span<uint8> uncertain) noexcept;

// step·final pass의 텍스처 입력이다(step은 setup·normals·downsampled, final은 normals·downsampled).
struct AmbientOcclusionPassImages {
    // AO 입력 setup(step만 — RGBA: 법선 × 0.5 + 0.5, 깊이 ÷ 131072)이다.
    AmbientOcclusionImage setup;
    // upsample 법선·깊이(앞 단계 입력 setup)와 upsample AO(앞 단계 출력, R)다.
    AmbientOcclusionImage normals;
    AmbientOcclusionImage downsampledAo;
};

// step·final pass 하나를 계산한다(UE MainPSandCS — quad blur·final 식·깊이 경계 시험 포함). out은
// pass extent texel마다 AO(R — 사각형 밖은 건드리지 않음), uncertain은 위와 같다(quad 짝의 불확실도
// 옮긴다). 두 span은 extent 크기여야 한다.
ROCKS_RENDERER_API bool
ComputeAmbientOcclusionPassReference(const AmbientOcclusionReferenceInputs& inputs,
                                     const AmbientOcclusionPassParameters& parameters,
                                     const AmbientOcclusionPassImages& images, IntVec2 extent,
                                     Span<float> out, Span<uint8> uncertain) noexcept;

} // namespace rocks::render
