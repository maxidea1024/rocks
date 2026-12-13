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
    // 그릴 수집 bit(SimpleElementCollectionBit — Normal, 디버그 그리기 빌드가 아니면 Debug도)다.
    uint32 collectionMask = 0;
};

// vertices의 collectionMask 수집을 그리는 pass를 더한다. 그 수집에 정점이 없으면 아무것도 하지
// 않는다. 오류: 셰이더 없음 NotFound(호출자가 Error 한 번), 파이프라인·그래프 실패.
Result<void> AddSimpleElementPass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                  const SimpleElementPassInputs& inputs) noexcept;

// 합성(PC9a·PC9b — 39.5b절 RS13b) 입력이다. 표시 대상은 스왑체인(null이 아니면) 또는 표시 텍스처다.
struct SimpleElementCompositeInputs {
    const SimpleElementViewVertices* vertices = nullptr;
    RenderSimpleElementCollection collection = RenderSimpleElementCollection::Debug;
    // 장면 깊이(1표본 — MSAA는 resolve된 것, reversed Z)다.
    GraphTexture sceneDepth;
    graphics::SwapChainHandle swapChain;
    GraphTexture outputTexture;
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 가려진 World 조각을 어둡게 dither로 그린다(PC9a), 아니면 버린다(PC9b).
    bool occludedDither = false;
};

// collection의 정점을 표시 대상의 출력 사각형에 그리는 합성 pass를 더한다(World는 장면 깊이 판정,
// Foreground는 판정 없음). 그 수집에 정점이 없으면 pass가 없다(false). 오류: 셰이더 없음 NotFound,
// 파이프라인·그래프 실패.
Result<bool> AddSimpleElementComposite(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                       const SimpleElementCompositeInputs& inputs) noexcept;

} // namespace rocks::render
