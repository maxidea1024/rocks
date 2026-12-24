#pragma once

#include <Base/Types.h>
#include <Renderer/RenderView.h>

// 구운 그림자 mask(Docs/Design/Renderer 30.6.7절 RS7e2b)를 읽을 수 있는 렌더 경로다. 읽지 못하는
// view는 Stationary 광원을 장면 전체 동적 그림자로 그린다(LightShadowRule.h). 렌더 lane은 적용 전에
// 매 프레임 RendererGpu::StaticShadowCapsFor(장치)를 Renderer::SetStaticShadowCaps로 넣는다.
//
// 사용 예:
//   renderer.SetStaticShadowCaps(gpu.StaticShadowCapsFor(device));
//   const bool reads = ReadsStaticShadows(view.renderPath, renderer.GetStaticShadowCaps());
namespace rocks::render {

struct StaticShadowCaps {
    // Forward+ base pass가 라이트맵과 함께 표본한다(프로젝트 셰이더에 정적 조명이 있음).
    bool forward = false;
    // Deferred는 GBuffer E로 나르고, 다층 저장은 화소 데이터 배열의 끝 장을 거친다. 두 저장 모두 색
    // 대상 여섯과 대상마다의 쓰기 mask가 있어야 한다.
    bool deferred = false;
};

// path로 그리는 view가 mask를 읽는가다.
constexpr bool ReadsStaticShadows(RenderPath path, const StaticShadowCaps& caps) noexcept {
    return path == RenderPath::ForwardPlus ? caps.forward
                                           : path == RenderPath::Deferred && caps.deferred;
}

} // namespace rocks::render
