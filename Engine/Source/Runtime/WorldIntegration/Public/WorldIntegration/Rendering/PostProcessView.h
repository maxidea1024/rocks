#pragma once

#include <Base/Types.h>
#include <RenderData/PostSettings.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

// ApplyPostProcessToView 결과다. applied는 옮긴 override 필드 수, unsupported는 렌더러에 대응이
// 없어 옮기지 못한 override 필드 수이고, firstUnsupported는 그중 첫 필드의 UE 속성 이름(없으면
// nullptr — 정적 문자열)이다.
struct PostProcessViewApply {
    uint32 applied = 0;
    uint32 unsupported = 0;
    const char* firstUnsupported = nullptr;
};

// 혼합한 World 후처리 값(BlendPostProcessVolumes 결과)을 장면 view 후처리(render::PostSettings)에
// 옮긴다(Docs/Design/EngineRuntime 28.4.1절 — UE FSceneView::FinalPostProcessSettings 대응).
// override 표지가 켜진 필드만 옮기고, 꺼진 필드는 post의 호스트 값을 그대로 둔다. 렌더러에 대응이
// 없는 override(색 보정·DOF 초점·motion blur·노출 Basic·ACES·bloom Convolution 등)는 옮기지 않고
// 세어 돌려준다 — 호출자가 경고로 알린다(조용히 버리지 않음).
//
// 사용 예(view 공급에서 프레임마다):
//   PostProcessSettings blended;
//   if (auto applied = BlendPostProcessVolumes(world, scratch, cameraLocation, blended)) {
//       const PostProcessViewApply result = ApplyPostProcessToView(blended, view.post);
//       if (result.unsupported != 0) { /* Warning: result.firstUnsupported */ }
//   }
//
// 스레드: 순수 함수다(어느 스레드에서도 부를 수 있다).
ROCKS_WORLDINTEGRATION_API PostProcessViewApply
ApplyPostProcessToView(const PostProcessSettings& settings, render::PostSettings& post) noexcept;

} // namespace rocks
