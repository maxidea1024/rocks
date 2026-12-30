#pragma once

#include <Base/Types.h>
#include <Graphics/PipelineState.h>
#include <RendererShaders/RendererShaderParameters.h>

// alpha holdout 판정과 환경 합성 blend다(Docs/Design/Renderer 46장 HO2·HO3).
namespace rocks::render {

// view가 primitive alpha holdout을 하는가다(46.5절 HO2 — UE IsPrimitiveAlphaHoldoutEnabled,
// SceneRendering.cpp:6633–6643). 조건은 넷이다: 렌더러 지원
// (render.deferred.support_primitive_alpha_holdout → RendererDesc::supportPrimitiveAlphaHoldout),
// 알파 전파(PostSettings::propagateAlpha), view 허용(ViewDesc::allowPrimitiveAlphaHoldout), 반사·
// 하늘빛 capture view가 아님. 참이면 RenderInstanceAlphaHoldout 인스턴스가 장면 색 (0, 0, 0, 1)로
// 그려진다(출력 알파에서 배경처럼 투명).
//
// 예: PrimitiveAlphaHoldoutEnabled(true, true, true, false)는 참이고, capture view(마지막 인자
// 참)는 늘 거짓이다.
constexpr bool PrimitiveAlphaHoldoutEnabled(bool support, bool propagateAlpha, bool allowed,
                                            bool reflectionCapture) noexcept {
    return support && propagateAlpha && allowed && !reflectionCapture;
}

// 환경 holdout view 표지다(46.6절 HO3 — UE EnvironmentComponentsFlags,
// SceneRendering.cpp:1743–1775). 인자 셋은 장면에 그 환경(하늘 대기·볼륨 구름·height fog)이 있고
// holdout인가다. view가 holdout을 허용하지 않거나(ViewDesc::allowPrimitiveAlphaHoldout) 반사·하늘빛
// capture view면 0이다(UE capture view 소비자는 view holdout 켬·360 방식 아님으로 거른다 — 결과가
// 같다).
//
// 예: EnvironmentHoldoutViewFlags(false, false, true, true, false) == ViewFlagHeightFogHoldout.
constexpr uint32 EnvironmentHoldoutViewFlags(bool skyAtmosphereHoldout, bool volumetricCloudHoldout,
                                             bool heightFogHoldout, bool allowed,
                                             bool reflectionCapture) noexcept {
    if (!allowed || reflectionCapture) {
        return 0u;
    }

    return (skyAtmosphereHoldout ? ViewFlagSkyAtmosphereHoldout : 0u) |
           (volumetricCloudHoldout ? ViewFlagVolumetricCloudHoldout : 0u) |
           (heightFogHoldout ? ViewFlagHeightFogHoldout : 0u);
}

// 하늘·안개 합성 blend 방식이다(46.6절 HO3 — UE FogRendering.cpp:551–570·
// SkyAtmosphereRendering.cpp:2093–2113). 셰이더 alpha는 Rgb면 투과 T, 나머지는 coverage 1 − T다.
enum class EnvironmentAlphaBlend : uint8 {
    // 전파 끔: RGB만, dst = rgb + dst × T(One·SrcAlpha).
    Rgb,
    // 전파: 색 dst = rgb + dst × T, alpha a × T(환경이 배경을 가린다 — Zero·InvSrcAlpha).
    Propagate,
    // 전파 + holdout: 색은 같고 alpha = coverage + a × T(환경이 뚫린다 — One·InvSrcAlpha).
    Holdout
};

// 방식의 색 attachment blend다.
constexpr graphics::ColorTargetBlend
EnvironmentAlphaBlendState(EnvironmentAlphaBlend mode) noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    if (mode == EnvironmentAlphaBlend::Rgb) {
        blend.destinationColor = graphics::BlendFactor::SourceAlpha;
        blend.sourceAlpha = graphics::BlendFactor::Zero;
        blend.destinationAlpha = graphics::BlendFactor::One;
        blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                          graphics::ColorWriteMask::Blue;
        return blend;
    }

    blend.destinationColor = graphics::BlendFactor::InverseSourceAlpha;
    blend.sourceAlpha = mode == EnvironmentAlphaBlend::Holdout ? graphics::BlendFactor::One
                                                               : graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::InverseSourceAlpha;
    blend.writeMask = graphics::ColorWriteMask::All;
    return blend;
}

// height fog pass의 blend 방식이다(UE FogRendering.cpp:551–570): 전파가 없으면 Rgb, 안개 holdout ∧
// view holdout 켬(ViewFlagPrimitiveAlphaHoldout)이면 Holdout, 아니면 Propagate다.
constexpr EnvironmentAlphaBlend HeightFogAlphaBlendFor(uint32 viewFlags) noexcept {
    if ((viewFlags & ViewFlagPropagateAlpha) == 0u) {
        return EnvironmentAlphaBlend::Rgb;
    }

    return (viewFlags & ViewFlagHeightFogHoldout) != 0u &&
                   (viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0u
               ? EnvironmentAlphaBlend::Holdout
               : EnvironmentAlphaBlend::Propagate;
}

// 하늘 대기 pass의 blend 방식이다(UE SkyAtmosphereRendering.cpp:1995–1996·2097–2108 — host는 view
// holdout 켬을 보지 않는다): 전파가 없으면 Rgb, 대기 holdout bit면 Holdout, 아니면 Propagate다.
constexpr EnvironmentAlphaBlend SkyAtmosphereAlphaBlendFor(uint32 viewFlags) noexcept {
    if ((viewFlags & ViewFlagPropagateAlpha) == 0u) {
        return EnvironmentAlphaBlend::Rgb;
    }

    return (viewFlags & ViewFlagSkyAtmosphereHoldout) != 0u ? EnvironmentAlphaBlend::Holdout
                                                            : EnvironmentAlphaBlend::Propagate;
}

// 볼륨 구름 VRT 합성 blend다(44.5f절 VC6i — UE VolumetricRenderTarget.cpp:1052–1063). 셰이더 출력은
// (휘도, 투과 T)이고 색은 늘 dst = rgb + dst × T(One·SrcAlpha)다. 전파
// view(ViewFlagPropagateAlpha)면 알파도 a × T(Zero·SrcAlpha — 구름이 배경을 가린다)로 쓰고, 아니면
// RGB만 쓴다. holdout 덮개를 알파에 더하는 두 번째 합성(UE Mode 3 전용)은
// VolumetricCloudHoldoutComposeBlend다(44.5g절 VC8e2).
//
// 예: VolumetricCloudComposeBlendFor(ViewFlagPropagateAlpha).writeMask == ColorWriteMask::All.
constexpr graphics::ColorTargetBlend VolumetricCloudComposeBlendFor(uint32 viewFlags) noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    if ((viewFlags & ViewFlagPropagateAlpha) != 0u) {
        blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
        blend.writeMask = graphics::ColorWriteMask::All;
        return blend;
    }

    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Red | graphics::ColorWriteMask::Green |
                      graphics::ColorWriteMask::Blue;
    return blend;
}

// 볼륨 구름이 holdout 덮개를 누적하는가다(44.5g절 VC8e2 — UE bAccumulateAlphaHoldOut,
// VolumetricCloudRendering.cpp:2844–2849): 볼륨 렌더 타깃 Mode 3 ∧ view holdout 켬
// (ViewFlagPrimitiveAlphaHoldout) ∧ 하늘 대기·볼륨 구름·height fog holdout bit 하나라도. 참이면
// 추적 CS가 덮개(R16Float — 구름 holdout이면 1 − 평균 투과율, 대기·안개 holdout이면 AP·안개가 가린
// 몫)를 쓰고, 합성 뒤 덮개 합성(VolumetricCloudHoldoutComposeBlend)이 장면 알파에 더한다. 직접
// 배치(반사· 하늘빛 capture)는 호출하는 쪽이 거른다.
//
// 예: VolumetricCloudAccumulatesHoldout(3, ViewFlagPrimitiveAlphaHoldout |
// ViewFlagVolumetricCloudHoldout)는 참이고, mode 1이거나 view holdout bit가 없으면 거짓이다.
constexpr bool VolumetricCloudAccumulatesHoldout(uint32 mode, uint32 viewFlags) noexcept {
    constexpr uint32 environment =
        ViewFlagSkyAtmosphereHoldout | ViewFlagVolumetricCloudHoldout | ViewFlagHeightFogHoldout;
    return mode == 3u && (viewFlags & ViewFlagPrimitiveAlphaHoldout) != 0u &&
           (viewFlags & environment) != 0u;
}

// 볼륨 구름 덮개 합성 blend다(44.5g절 VC8e2 — UE CW_ALPHA, BO_Add·BF_One·BF_One,
// VolumetricRenderTarget.cpp:1185–1201): 알파 = 알파 + 덮개이고 RGB는 쓰지 않는다.
//
// 예: VolumetricCloudHoldoutComposeBlend().writeMask == ColorWriteMask::Alpha.
constexpr graphics::ColorTargetBlend VolumetricCloudHoldoutComposeBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::One;
    blend.sourceAlpha = graphics::BlendFactor::One;
    blend.destinationAlpha = graphics::BlendFactor::One;
    blend.writeMask = graphics::ColorWriteMask::Alpha;
    return blend;
}

} // namespace rocks::render
