#pragma once

#include <RenderGraph/GraphTypes.h>
#include <Renderer/RaySceneGpu.h>

namespace rocks::render {

// Radia가 광선을 쏘는 장면이다(Docs/Design/RayScene 5장). binding.scene이 null이면 거리장을
// 추적한다.
struct RadiaRaySceneBinding {
    RaySceneBinding binding{};
    // GPU Scene 항목의 RGBA32Float 읽기 view다. 화면 probe와 반사만 읽는다.
    GraphBufferView gpuSceneInstances;
    // 카메라에서 이 거리(cm) 안의 인스턴스가 장면에 있다(RaySceneSettings::cullingRadius).
    float radius = 0.0f;
};

} // namespace rocks::render
