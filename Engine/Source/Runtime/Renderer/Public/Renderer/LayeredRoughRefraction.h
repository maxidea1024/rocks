#pragma once

#include <Base/Types.h>

// 겉층의 거친 굴절 설정과 CPU 참조 식이다(Docs/Design/LayeredSurface 11.2절 — UE Substrate opaque
// rough refraction). 거친 겉층 아래에서 올라온 빛은 겉층의 두께와 거칠기만큼 흐려진다. 다층 저장
// Deferred view만 한다. 그래프 쪽은 Renderer/LayeredRoughRefractionGpu.h다.
//
// 사용 예(거칠기 0.5, 두께 2 cm인 겉층이 카메라에서 1 m 앞에 있을 때 흐림의 픽셀 수):
//   const double radius = render::RoughRefractionPixelRadius(1.0, tanHalfFov, renderSize, false);
//   const double pixels = render::LayeredRoughRefractionPixels(0.5, 2.0, 1.0, radius);
namespace rocks::render {

// render.layered_surface.rough_refraction*다. 기본값은 CVar 기본값과 같다.
struct LayeredRoughRefractionSettings {
    bool enabled = false;
    // 흐림의 분산에 곱하는 값(0 이상)이다. 0이면 흐리지 않는다.
    float blurScale = 1.0f;

    bool Active() const noexcept {
        return enabled && blurScale > 0.0f;
    }
};

// 흐림의 표준 편차(픽셀)다. thickness는 겉층의 두께(cm), blurScale은 분산의 배율, pixelRadius는
// 픽셀 하나의 반경(cm — RoughRefractionPixelRadius)이다.
ROCKS_RENDERER_API double LayeredRoughRefractionPixels(double roughness, double thickness,
                                                       double blurScale,
                                                       double pixelRadius) noexcept;

} // namespace rocks::render
