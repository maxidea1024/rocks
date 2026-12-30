#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/FullscreenPixelShader.h>

// 겉층의 거친 굴절을 흐리는 pass 둘이다(Docs/Design/LayeredSurface 11.2절 — UE
// AddSubstrateOpaqueRoughRefractionPasses). closure 조명이 거친 굴절 화소의 최상층 빛을 topLight에
// 따로 두면, 화면 공간 산란 뒤의 장면 색을 가로·세로로 흐리고 최상층 빛을 더한다.
//
// 사용 예:
//   render::LayeredRoughRefractionShaders shaders;
//   (void)render::OpenLayeredRoughRefraction(allocator, engineSet, slots, shaders);
//   inputs.sceneColor = output.sceneColor;
//   inputs.topLight = output.layeredTopLight;
//   auto blurred = render::AddLayeredRoughRefractionPasses(graph, cache, engineSet, shaders,
//   inputs); if (blurred) { output.sceneColor = blurred.Value(); }
namespace rocks::render {

// 연 셰이더다.
struct LayeredRoughRefractionShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    FullscreenPixelShader pixel;
};

// view 하나의 입력이다(그래프 자원 — 같은 그래프의 것).
struct LayeredRoughRefractionInputs {
    // 장면 색, 거친 굴절 화소의 최상층 빛, 장면 깊이(reversed-Z), 화소 데이터의 단어 배열이다.
    GraphTexture sceneColor;
    GraphTexture topLight;
    GraphTexture depth;
    GraphTexture layeredSurface;
    // 흐림의 분산에 곱하는 값(LayeredRoughRefractionSettings::blurScale)이다.
    float blurScale = 1.0f;
    // 새 장면 색의 크기(입력과 같다)와 view 사각형(픽셀)이다.
    IntVec2 extent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // View 상수가 묶인 공유 상수 묶음이다(값으로 잡는다).
    const SharedConstantBindings* bindings = nullptr;
};

// 엔진 집합에서 셰이더를 연다. 실패: 집합에 LayeredRoughRefractionPixel이 없으면(DeferredLayered를
// 쿠킹하지 않음) 로그 없이 NotFound, FullscreenTriangleVertex가 없거나 지도를 만들 수 없으면 Log
// Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenLayeredRoughRefraction(Allocator& allocator, ShaderSet& shaders,
                           const SharedConstantSlotTable& slots,
                           LayeredRoughRefractionShaders& out) noexcept;

// pass 둘을 넣고 새 장면 색(RendererSceneColorFormat, 1표본)을 돌려준다. view 사각형 밖은 clear
// 값이다. 실패: 열지 않은 셰이더·빈 입력 InvalidArgument, 그래프 텍스처·arena·파이프라인 오류.
ROCKS_RENDERER_API Result<GraphTexture>
AddLayeredRoughRefractionPasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                const LayeredRoughRefractionShaders& opened,
                                const LayeredRoughRefractionInputs& inputs) noexcept;

} // namespace rocks::render
