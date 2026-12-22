#pragma once

#include <Base/Types.h>
#include <RenderData/PostSettings.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

// ApplyPostProcessToView 결과다. applied는 옮긴 override 필드 수다.
struct PostProcessViewApply {
    uint32 applied = 0;
};

// 혼합한 World 후처리 값(BlendPostProcessVolumes 결과)을 장면 view 후처리(render::PostSettings)에
// 옮긴다(Docs/Design/EngineRuntime 28.4.1절 — UE FSceneView::FinalPostProcessSettings 대응).
// override 표지가 켜진 필드만 옮기고, 꺼진 필드는 post의 호스트 값을 그대로 둔다. World의 모든
// 필드에 렌더러 대응이 있다.
//
// 사용 예(view 공급에서 프레임마다):
//   PostProcessSettings blended;
//   if (auto applied = BlendPostProcessVolumes(world, scratch, cameraLocation, blended)) {
//       ApplyPostProcessToView(blended, view.post);
//   }
//
// 스레드: 순수 함수다(어느 스레드에서도 부를 수 있다).
ROCKS_WORLDINTEGRATION_API PostProcessViewApply
ApplyPostProcessToView(const PostProcessSettings& settings, render::PostSettings& post) noexcept;

} // namespace rocks
