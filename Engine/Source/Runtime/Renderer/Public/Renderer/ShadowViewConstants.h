#pragma once

#include <RendererShaders/RendererShaderParameters.h>

// 그림자 view의 머티리얼 문맥이다(Docs/Design/Renderer 53.3절 — UE ModifyViewForShadow). 머티리얼을
// 평가하는 그림자 pass가 이 View 상수를 묶는다.
//
// 사용 예(RendererGpu — 그림자 view마다):
//   ViewConstants constants;
//   MakeShadowViewConstants(setup, context.view, context.constants, constants);
namespace rocks::render {

struct RenderView;
struct ShadowViewSetup;

// context view(ShadowViewSetup::contextView)의 View 상수 scene에서 그림자 view의 상수를 만든다.
// 카메라 위치·카메라 view 행렬·시간은 그대로다. view 회전은 광원 기저, 화면 사각형은 atlas 타일,
// 투영은 jitter 없는 context 투영이고, 텍스처 LOD bias는 0, 표본 수는 1이다.
ROCKS_RENDERER_API void MakeShadowViewConstants(const ShadowViewSetup& setup,
                                                const RenderView& context,
                                                const ViewConstants& scene,
                                                ViewConstants& out) noexcept;

} // namespace rocks::render
