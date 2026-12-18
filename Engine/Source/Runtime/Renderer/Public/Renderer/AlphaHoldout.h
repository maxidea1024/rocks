#pragma once

// primitive alpha holdout 판정이다(Docs/Design/Renderer 46장 HO2).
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

} // namespace rocks::render
