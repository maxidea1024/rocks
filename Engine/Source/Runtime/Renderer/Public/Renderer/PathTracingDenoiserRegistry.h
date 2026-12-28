#pragma once

#include <Core/Module/HostServiceKey.h>
#include <Renderer/PathTracingDenoiser.h>

namespace rocks::render {

// 호스트가 HostServices에 올리는 잡음 제거기 공장의 등록부다(Docs/Design/RayScene 11.5절 — UE
// RegisterSpatialDenoiser). TemporalUpscalerRegistry와 같은 계약이다: 플러그인 모듈의 Startup이
// 공장을 넣고 Shutdown이 뺀다. 렌더러는 RendererGpuDesc::pathTracingDenoisers로 받아
// RendererLaneScenes::Open에서 한 번 만든다. 자리는 하나다.
//
// 사용 예:
//   if (auto* denoisers = context.Services().Find<PathTracingDenoiserRegistry>()) {
//       claimed_ = denoisers->Claim(&CreateMyDenoiser);
//   }
class PathTracingDenoiserRegistry final {
public:
    // 비어 있으면 factory를 넣고 참이다(같은 factory면 참). null이거나 다른 factory가 있으면
    // 거짓이고 그대로 둔다.
    bool Claim(PathTracingDenoiserFactory factory) noexcept {
        const bool free = factory_ == nullptr || factory_ == factory;
        if (factory == nullptr || !free) {
            return false;
        }

        factory_ = factory;
        return true;
    }

    // 자기 factory일 때만 비운다.
    void Release(PathTracingDenoiserFactory factory) noexcept {
        if (factory_ == factory) {
            factory_ = nullptr;
        }
    }

    // 없으면 null이다.
    PathTracingDenoiserFactory Factory() const noexcept {
        return factory_;
    }

private:
    PathTracingDenoiserFactory factory_ = nullptr;
};

} // namespace rocks::render

ROCKS_DECLARE_HOST_SERVICE(rocks::render::PathTracingDenoiserRegistry, ROCKS_RENDERER_API)
