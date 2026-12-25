#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/PostSettings.h>

// 반투명 묶음과 분리 반투명 합성 자리의 판정이다(Docs/Design/Renderer 28.4.2절 RS5c3 — UE
// ShouldDrawInTranslucentBasePass·IsSeparateTranslucencyEnabled·PostProcessing의 합성 자리).
// 렌더러가 투명 batch를 나누고 AfterMotionBlur 합성 자리를 고를 때 쓰고, 단위 시험이 UE 규칙을
// 대조한다.
//
// 예:
//   const render::TranslucencyBucket bucket =
//       render::TranslucencyBucketOf(material.traits.translucencyPass, view.translucencySeparate);
//   if (bucket == render::TranslucencyBucket::AfterDepthOfField) { /* 분리 버퍼에 그린다 */ }
namespace rocks::render {

// 투명 batch를 그리는 묶음이다(UE ETranslucencyPass의 Standard·AfterDOF·AfterMotionBlur — Modulate
// 판은 같은 묶음 안에서 블렌드 모드로 고른다).
enum class TranslucencyBucket : uint8 {
    // 장면색(또는 28.4.1절 분리 색)에 바로 그린다. 분리가 허용되지 않으면 모든 반투명이 여기다(UE
    // TPT_AllTranslucency).
    Standard = 0,
    // AfterDOF 분리 색·투과에 그려 굴절 뒤에 합성한다.
    AfterDepthOfField = 1,
    // AfterMotionBlur 분리 색에 그려 TAA 뒤(또는 AfterDOF 합성 바로 뒤)에 합성한다.
    AfterMotionBlur = 2
};

// 머티리얼 pass와 view의 분리 허용(설정 ∧ capture face view 아님)으로 묶음을 정한다. 허용이
// 아니면 늘 Standard다(UE bAllowTranslucencyAfterDOF 거짓 → AllTranslucency).
ROCKS_RENDERER_API TranslucencyBucket TranslucencyBucketOf(material::TranslucencyPass pass,
                                                           bool separateAllowed) noexcept;

// DOF view에서 AfterDOF 반투명을 DOF 앞에 그리기 시작하는 view 깊이(cm)다(51.5.9절 PP2d — UE
// AutoBeforeDOFTranslucencyBoundary): focalDistance ÷ clamp(1 − autoBefore, 0.01, 1). DOF를 넣지
// 않거나 autoBefore가 음수면 0(옮기지 않는다)이다.
//
// 예: 초점 200 cm, autoBefore 0.5 → 400 cm보다 먼 AfterDOF 반투명은 배경과 함께 흐려진다.
ROCKS_RENDERER_API float TranslucencyDepthOfFieldBoundary(bool depthOfField, float focalDistance,
                                                          float autoBefore) noexcept;

// 위 판정에 DOF 경계를 더한다: boundary가 0보다 크고 viewDistance(물체 중심의 view 깊이)가 그보다
// 멀면 AfterDOF가 Standard로 바뀐다. 다른 묶음은 그대로다(UE ShouldDraw — BasePassRendering.cpp).
ROCKS_RENDERER_API TranslucencyBucket TranslucencyBucketOf(material::TranslucencyPass pass,
                                                           bool separateAllowed, float viewDistance,
                                                           float boundary) noexcept;

// 셰이더가 배경 투과를 직접 내는 머티리얼의 블렌드 방식이다(얇은 투명 — Renderer 32.12절 RS9d2, 색
// 투과 합성 — LayeredSurface 10.3절, UE IsDualBlendingEnabled).
enum class TransmittanceBlend : uint8 {
    // 셰이더가 투과를 내지 않는다(머티리얼 블렌드 모드의 블렌드).
    None = 0,
    // dual-source 블렌드: 원본 0이 더하는 색, 원본 1이 배경에 곱하는 투과다.
    DualSource = 1,
    // premultiplied, 투과는 회색 α다. dual-source가 없는 형식(GLES31_ANDROID)과, 색 투과를 고르지
    // 않은 Translucent 합성이다.
    GreyTransmittance = 2
};

// 투명 그리기 pass의 블렌드 자리다(UE ETranslucencyPass의 pass별 dual 블렌드 —
// TranslucentRendering.cpp GetTranslucentBlendState).
enum class TranslucentBlendPass : uint8 {
    // Standard(장면색 또는 28.4.1절 분리 색) — dual은 색 (One, Src1Color)·α (One, Src1Alpha).
    Standard = 0,
    // AfterDOF·AfterMotionBlur 분리 색 — dual은 색 (One, Src1Color)·α 그대로(Zero, One).
    Separated = 1,
    // StandardModulate·AfterDOFModulate 투과 — dual은 색 (Zero, Src1Color)·α 그대로.
    Modulate = 2,
    // 반투명 holdout 누적(46.7절 HO4 — UE TPT_TranslucencyHoldout): 모든 블렌드
    // 모드·ThinTranslucent가 색 (One, SrcAlpha)·α (Zero, SrcAlpha)다(rgb 배경 가시도, α 경로 투과 —
    // UE와 달리 Additive도).
    Holdout = 3
};

// 머티리얼의 블렌드 모드, shading model 집합(1u << ShadingModel), traits composesTransmittance와
// 셰이더 형식 사실 dualSourceBlending으로 투과 블렌드 방식을 정한다(UE IsDualBlendingEnabled —
// 머티리얼 규칙이 ThinTranslucent를 단일 모델로 막는다).
//
//   ThinTranslucent 모델                         형식이 지원하면 DualSource, 아니면
//   GreyTransmittance 합성 ∧ TranslucentColoredTransmittance       위와 같다 합성 ∧ Translucent
//   GreyTransmittance 그 밖                                        None
ROCKS_RENDERER_API TransmittanceBlend TransmittanceBlendOf(BlendMode mode, uint32 shadingModels,
                                                           bool composesTransmittance,
                                                           bool formatDualSourceBlending) noexcept;

// 투명 batch의 블렌드다(28.3절 — UE GetTranslucentBlendState). pass가 Holdout이면 늘 누적
// 블렌드다(46.7절 HO4). 그 밖에 transmittance가 None이면 블렌드 모드의 블렌드(pass와 무관 —
// Modulate는 RGB만 쓰는 DestColor 곱, AlphaHoldout은 색 (Zero, InvSrcAlpha)·α (One, InvSrcAlpha)),
// DualSource면 pass별 dual 블렌드, GreyTransmittance면 premultiplied (One, InvSrcAlpha)·α (Zero,
// InvSrcAlpha)다.
ROCKS_RENDERER_API graphics::ColorTargetBlend
TranslucentBlendFor(BlendMode mode, TransmittanceBlend transmittance,
                    TranslucentBlendPass pass) noexcept;

// batch가 Modulate 투과 pass(StandardModulate·AfterDOFModulate)에도 그려지는지다(UE: Modulate
// 블렌드 또는 dual 블렌드 머티리얼).
ROCKS_RENDERER_API bool DrawsInTranslucentModulatePass(BlendMode mode,
                                                       TransmittanceBlend transmittance) noexcept;

// AfterMotionBlur 분리 색을 후처리 사슬의 TAA·motion blur 바로 뒤에서 합성하는지다(1표본이고 둘
// 가운데 하나라도 있는 view만 — 그 밖은 AfterDOF 합성 바로 뒤, 28.4.2·51.6.7절). sampleCount는 view
// 표본 수, motionBlur는 그 view에 motion blur를 그리는가다.
ROCKS_RENDERER_API bool AfterMotionBlurComposedInPost(uint32 sampleCount,
                                                      AntiAliasingMethod antiAliasing,
                                                      bool motionBlur) noexcept;

} // namespace rocks::render
