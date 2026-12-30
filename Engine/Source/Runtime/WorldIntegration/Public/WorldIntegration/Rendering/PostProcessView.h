#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <World/PostProcess/PostProcessSettings.h>
#include <World/PostProcess/PostProcessVolumeBlending.h>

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
// 화면을 그리는 호스트는 볼륨 모으기와 에셋까지 하는 ApplyWorldPostProcessToView를 쓴다.
//
// 스레드: 순수 함수다(어느 스레드에서도 부를 수 있다).
ROCKS_WORLDINTEGRATION_API PostProcessViewApply
ApplyPostProcessToView(const PostProcessSettings& settings, render::PostSettings& post) noexcept;

// ApplyWorldPostProcess의 입력이다.
struct WorldPostProcessRequest {
    // 볼륨을 고르는 위치다(보통 카메라 위치).
    Vec3d viewLocation;
    // 섞기를 시작할 값이다(MakePostProcessDefaults — null이면 World 기본값에서 시작한다).
    const PostProcessSettings* defaults = nullptr;
    // 볼륨 다음에 섞는 카메라 쪽 층이다(CameraDirector::CollectPostProcessLayers). 카메라가 없으면
    // 비운다.
    Span<const PostProcessLayer> cameraLayers;
    // null이 아니면 층의 후처리 머티리얼을 이 목록 뒤에 섞어 더한다(51.9.7절). 새 목록은 그
    // 프레임의 RenderSceneConnection::BuildFrame이 끝날 때까지 유효하다.
    Span<const render::ViewPostMaterial>* postMaterials = nullptr;
};

// 한 view의 후처리를 정해 post에 싣는다(Docs/Design/Renderer 51.9.3·51.9.4절 — UE
// StartFinalPostprocessSettings와 그 뒤 카메라 층): 기본값 → 볼륨 → 카메라 층 순서로 숫자 설정을
// 섞어 옮기고, 같은 층의 텍스처와 커브를 싣는다. 걸린 볼륨 수를 돌려준다. 에셋은 World에
// RenderSceneSubsystem이 연결돼 있을 때만 싣는다. scratch는 층 목록에 쓴다. 오류(post는 그대로다):
// OutOfMemory, 비유한 viewLocation(InvalidArgument).
//
// 장면 view를 채우는 호스트는 아래 ApplyWorldPostProcessToView를 쓴다.
//
// 스레드: World의 게임 스레드 전용이다. 다른 World With 콜백 안에서 부르지 않는다.
ROCKS_WORLDINTEGRATION_API Result<uint32>
ApplyWorldPostProcess(World& world, Allocator& scratch, const WorldPostProcessRequest& request,
                      render::PostSettings& post) noexcept;

// view.cameraLocation의 후처리를 view.post와 view.postMaterials에 싣는다. 시작값은 프로젝트 기본값
// CVar(render.default.*)다. view.exposureSettings를 먼저 채운 뒤에 부른다(밝기 단위를 거기서
// 읽는다). 반환·오류·스레드는 ApplyWorldPostProcess와 같다.
//
// 사용 예(RenderSceneViewSource 함수 안):
//   out[0].cameraLocation = camera.location;
//   render::FillViewExposureSettings(out[0].exposureSettings);
//   auto volumes = ApplyWorldPostProcessToView(world, scratch, cameraLayers.View(), out[0]);
ROCKS_WORLDINTEGRATION_API Result<uint32>
ApplyWorldPostProcessToView(World& world, Allocator& scratch,
                            Span<const PostProcessLayer> cameraLayers,
                            render::ViewDesc& view) noexcept;

} // namespace rocks
