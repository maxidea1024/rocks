#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/PostVisualizeDepthOfField.h>

// DOF 가시화 색 PS(Docs/Design/Renderer 51.5.11절 PP2f)의 열기와 pass다. 사슬이 tone map 뒤에
// 넣는다.
namespace rocks::render {

struct VisualizeDepthOfFieldShaders {
    GraphicsPipelineRequest request;
    uint32 colorSlot = 0;
    uint32 depthSlot = 0;
};

// 엔진 집합에서 PS를 연다. 셰이더가 없으면(옛 쿠킹) Error를 남기고 그 오류를 준다.
Result<void> OpenVisualizeDepthOfField(ShaderSet& shaders,
                                       VisualizeDepthOfFieldShaders& out) noexcept;

struct VisualizeDepthOfFieldPassInputs {
    const DepthOfFieldVisualization* visualization = nullptr;
    // tone map 뒤 LDR(format, 원점 사각형 size)이다.
    GraphTexture color;
    // 1표본 장면 깊이(device Z)와 그 안의 view 사각형이다. 크기가 size와 달라도 된다.
    GraphTexture depth;
    IntVec2 depthMin;
    IntVec2 depthSize;
    // color와 같은 형식·크기인 출력이다. 전체를 덮는다.
    GraphTexture output;
    graphics::PixelFormat format = PostLdrFormat;
    IntVec2 size;
};

Result<void> AddVisualizeDepthOfFieldPass(RenderGraph& graph, PipelineCache& cache,
                                          const VisualizeDepthOfFieldShaders& opened,
                                          const VisualizeDepthOfFieldPassInputs& inputs) noexcept;

} // namespace rocks::render
