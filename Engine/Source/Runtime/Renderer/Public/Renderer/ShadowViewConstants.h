#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Renderer/InstanceVisibility.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 그림자 view의 머티리얼 문맥이다(Docs/Design/Renderer 53.3절 — UE ModifyViewForShadow). 머티리얼을
// 평가하는 그림자 pass가 이 View 상수를 묶는다.
//
// 사용 예(RendererGpu — 그림자 view마다):
//   ViewConstants constants;
//   MakeShadowViewConstants(setup, context.view, context.constants, constants);
namespace rocks::render {

struct RenderView;
struct RenderViewResult;
struct ShadowViewSetup;

// 화면의 View 상수 scene에서 가상 그림자의 풀에 그리는 pass의 상수를 만든다
// (Docs/Design/VirtualShadows 5.6절). MakeShadowViewConstants에서 그림자 view마다 다른 값(view
// 공간의 축, 화면 사각형)만 뺀 것이다. 그 값은 셰이더가 맵 자료에서 읽는다.
//
// 사용 예: MakeVirtualShadowViewConstants(view.view, view.constants, constants);
ROCKS_RENDERER_API void MakeVirtualShadowViewConstants(const RenderView& context,
                                                       const ViewConstants& scene,
                                                       ViewConstants& out) noexcept;

// context view(ShadowViewSetup::contextView)의 View 상수 scene에서 그림자 view의 상수를 만든다.
// 카메라 위치·카메라 view 행렬·시간은 그대로다. view 회전은 광원 기저, 화면 사각형은 atlas 타일,
// 투영은 jitter 없는 context 투영이고, 텍스처 LOD bias는 0, 표본 수는 1이다.
ROCKS_RENDERER_API void MakeShadowViewConstants(const ShadowViewSetup& setup,
                                                const RenderView& context,
                                                const ViewConstants& scene,
                                                ViewConstants& out) noexcept;

// 인스턴스마다의 그리기 거리를 재는 카메라를 out에, 그 수를 count에 담는다(55.5절). cameras는
// ShadowInstanceDistanceViews()의 결과이고, origin은 이 그림자의 정점 셰이더가 쓰는 카메라
// 위치(문맥 view의 카메라)다. 남는 칸은 0이다.
//
// 사용 예:
//   WriteShadowCullCameras(cameras, origin, constants.shadowCullCameras,
//                          constants.shadowLinearDepth.z);
ROCKS_RENDERER_API void WriteShadowCullCameras(Span<const RenderViewResult> cameras,
                                               const Vec3d& origin,
                                               shader::ShaderFloat4 (&out)[MaxShadowCullCameras],
                                               float& count) noexcept;

} // namespace rocks::render
