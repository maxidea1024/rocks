#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/SimpleElementVertices.h>

// 단순 요소 일반 경로 pass다(Docs/Design/Renderer 39.5a절 RS13a — UE BasePassRendering
// RenderEditorPrimitives). 불투명 장면 뒤·안개 앞에 장면 색·장면 깊이로 그린다: World는 깊이
// 시험(GreaterEqual — reversed Z)·쓰기, Foreground는 Always·쓰기로 한 번 다음 깊이 시험으로 한
// 번이다. 색은 sRGB → 선형이다(tone map을 받는다).
namespace rocks::render {

struct SimpleElementPassInputs {
    const SimpleElementViewVertices* vertices = nullptr;
    GraphTexture sceneColor;
    GraphTexture depth;
    graphics::PixelFormat depthFormat = graphics::PixelFormat::Unknown;
    uint32 sampleCount = 1;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// vertices의 모든 수집(RS13a는 디버그·편집도 일반 경로)을 그리는 pass를 더한다. 정점이 없으면
// 아무것도 하지 않는다. 오류: 셰이더 없음 NotFound(호출자가 Error 한 번), 파이프라인·그래프 실패.
Result<void> AddSimpleElementPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const SimpleElementPassInputs& inputs) noexcept;

} // namespace rocks::render
