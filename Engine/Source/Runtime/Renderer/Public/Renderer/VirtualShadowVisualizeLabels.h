#pragma once

#include <Base/Types.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/VirtualShadowLightStats.h>
#include <Renderer/VirtualShadowPagesGpu.h>

namespace rocks::render {

class PostCanvasText;

// 가상 그림자 시각화에 쓸 글자의 재료다.
struct VirtualShadowVisualizationLabels {
    VirtualShadowVisualization mode = VirtualShadowVisualization::None;
    VirtualShadowPageStats pages;
    VirtualShadowLightStats lights;
};

// 종류의 이름, 색의 뜻, 통계를 왼쪽 위에 더한다(Docs/Design/VirtualShadows 13.6절). 더한 줄 수를
// 준다. None이면 0이다.
//
// 사용 예:
//   PostCanvasText text;
//   (void)AddVirtualShadowVisualizationLabels(text, {mode, pageStats, lightStats});
ROCKS_RENDERER_API uint32 AddVirtualShadowVisualizationLabels(
    PostCanvasText& canvas, const VirtualShadowVisualizationLabels& labels) noexcept;

} // namespace rocks::render
