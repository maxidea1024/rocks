#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/PostSettings.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

class World;

// ApplyPostProcessToView 결과다. applied는 옮긴 override 필드 수다.
struct PostProcessViewApply {
    uint32 applied = 0;
};

// 혼합한 World 후처리 값(BlendPostProcessVolumes 결과)을 장면 view 후처리(render::PostSettings)에
// 옮긴다(Docs/Design/EngineRuntime 28.4.1절 — UE FSceneView::FinalPostProcessSettings 대응).
// override 표지가 켜진 필드만 옮기고, 꺼진 필드는 post의 호스트 값을 그대로 둔다. World의 모든
// 필드에 렌더러 대응이 있다.
//
// 화면을 그리는 호스트는 볼륨 모으기와 에셋까지 하는 ApplyWorldPostProcess를 쓴다.
//
// 스레드: 순수 함수다(어느 스레드에서도 부를 수 있다).
ROCKS_WORLDINTEGRATION_API PostProcessViewApply
ApplyPostProcessToView(const PostProcessSettings& settings, render::PostSettings& post) noexcept;

// viewLocation에 걸린 World 후처리를 모두 view에 싣는다(Docs/Design/Renderer 51.9.3절): 볼륨을 모아
// 숫자 설정을 섞어 옮기고, 같은 층의 텍스처와 커브를 싣는다. 걸린 층 수를 돌려준다. 에셋은 World에
// RenderSceneSubsystem이 연결돼 있을 때만 싣는다. scratch는 층 목록에 쓴다. 오류(post는 그대로다):
// OutOfMemory, 비유한 viewLocation(InvalidArgument).
//
// 사용 예(RenderSceneViewSource 함수 안):
//   out[0].cameraLocation = camera.location;
//   auto layers = ApplyWorldPostProcess(world, scratch, out[0].cameraLocation, out[0].post);
//
// 스레드: World의 게임 스레드 전용이다. 다른 World With 콜백 안에서 부르지 않는다.
ROCKS_WORLDINTEGRATION_API Result<uint32>
ApplyWorldPostProcess(World& world, Allocator& scratch, const Vec3d& viewLocation,
                      render::PostSettings& post) noexcept;

} // namespace rocks
