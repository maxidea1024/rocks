#include <Renderer/RendererGpu.h>

#include <Renderer/Renderer.h>
#include <Shared/RadiaLightingLayout.h>

// 렌더러가 surface cache 조명에 장면 표와 view를 잇는(Docs/Design/Renderer 37.5h절) 자리다.
namespace rocks::render {

Result<void> RendererGpu::PrepareRadiaLighting(const SceneGpuFrame& frame,
                                               RenderSceneId scene) noexcept {
    if (!renderer_->Radia().IsActive()) {
        radiaLighting_.Release(frame.retired);
        return Result<void>::Success();
    }

    RadiaSceneBinding tables;
    RadiaSurfaceBinding surface;
    if (!radiaScenes_.FindBinding(scene, frame.number, tables) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, surface)) {
        return Result<void>::Success();
    }

    return radiaLighting_.Prepare(frame, tables, surface, scene);
}

Result<void> RendererGpu::AddRadiaLighting(const SceneGpuFrame& frame, RenderSceneId scene,
                                           usize viewIndex, RadiaLightingInputs& inputs) noexcept {
    const RadiaLightingFrame& lighting = renderer_->RadiaLighting();
    if (lighting.views.IsEmpty() || lighting.views[0] != viewIndex ||
        !radiaScenes_.FindBinding(scene, frame.number, inputs.scene) ||
        !radiaSurfaces_.FindBinding(scene, frame.number, inputs.surface)) {
        return Result<void>::Success();
    }

    // 전역 거리장이 아직 없는 view는 추적하지 못하므로 뺀다. 첫 view에 없으면 이번에는 비추지
    // 않는다(광원의 위치가 그 카메라에 상대적이다).
    RadiaLightingView views[RadiaLightingMaxViews];
    usize count = 0;
    for (const uint32 index : lighting.views) {
        const RenderView& view = renderer_->Views()[index].view;
        if (globalDistanceFields_.FindBinding(scene, view.id, views[count].field)) {
            views[count++].view = &view;
        } else if (count == 0) {
            return Result<void>::Success();
        }
    }

    inputs.settings = renderer_->Radia().Settings();
    inputs.views = Span<const RadiaLightingView>(views, count);
    inputs.lights = &lighting.lights;
    inputs.firstClipmapExtent = lighting.firstClipmapExtent;
    // 거리장 객체가 없으면 격자 없이 전역 거리장만 추적한다(그것도 비어 있다).
    if (distanceFields_.FindBinding(scene, inputs.meshFields) &&
        inputs.meshFields.objectCount != 0) {
        inputs.shadowGrids = lighting.shadows.View();
    }

    return radiaLighting_.RecordLighting(frame, inputs, scene);
}

} // namespace rocks::render
