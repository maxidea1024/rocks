#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/RenderView.h>
#include <Renderer/SimpleElementVertices.h>

#include "RendererMaterialDraw.h"

// 단순 요소 일반 경로 pass다(Docs/Design/Renderer 39.5a절 RS13a — UE BasePassRendering
// RenderEditorPrimitives). 불투명 장면 뒤·안개 앞에 장면 색·장면 깊이로 그린다: World는 깊이
// 시험(GreaterEqual — reversed Z)·쓰기, Foreground는 Always·쓰기로 한 번 다음 깊이 시험으로 한
// 번이다. 색은 sRGB → 선형이다(tone map을 받는다).
namespace rocks::render {

// sprite 텍스처를 푸는 렌더 lane 상태다(39.5c절 RS13c). Ready 텍스처는 imported로 한 번 import하고,
// 아직 Ready가 아닌 텍스처의 run은 이번 프레임 그리지 않는다. 실패(Failed·Retired·모르는 handle)한
// 텍스처는 failedReported에 없으면 Warning 한 번이다. 하나라도 null이면 sprite를 그리지 않는다.
struct SimpleElementTextureSource {
    graphics::Device* device = nullptr;
    const RenderHandleTable* handles = nullptr;
    Array<ImportedTexture>* imported = nullptr;
    Array<RenderTextureRef>* failedReported = nullptr;
};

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
    SimpleElementTextureSource textures;
    // 편집 hit proxy 그림인가다(49.8절 SP-RN2c — UE DrawHitProxies의 BatchedViewElements). 참이면
    // vertices는 BuildSimpleElementHitProxyVertices 정점이고, sceneColor는 RGBA8Unorm hit proxy
    // 대상(1표본), depth는 그 깊이다. SIMPLE_ELEMENT_HIT_PROXY permutation이 id byte를 그대로 쓴다.
    bool hitProxy = false;
    // hitProxy일 때 섹션 대상(RGBA8Unorm — 49.10절 SP-RN2d)이다. 요소 자리는 0이 된다.
    GraphTexture hitProxySections;
};

// vertices의 collectionMask 수집을 그리는 pass를 더한다(hitProxy면 편집 hit proxy 대상에). 그
// 수집에 정점이 없으면 아무것도 하지 않는다. 오류: 셰이더 없음 NotFound(호출자가 Error 한 번),
// 파이프라인·그래프 실패.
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
    graphics::PixelFormat outputFormat = RendererDisplayFormat;
    IntVec2 outputRectMin;
    IntVec2 outputSize;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
    // 장면 깊이의 TAA jitter(render 픽셀 — TAA가 아니면 0)다. 합성 정점은 jitter가 없다.
    Vec2 sceneDepthJitter;
    // 가려진 World 조각을 어둡게 dither로 그린다(PC9a), 아니면 버린다(PC9b).
    bool occludedDither = false;
    // 가리는 삼각형 위에 얹는 요소의 그룹 깊이 여유(SimpleElementGroupMargin)다.
    Vec2 groupMargin;
    SimpleElementTextureSource textures;
};

// 그룹을 가리는 면 위에 얹는 선·점의 깊이 여유다(39.5f절): 그 자리에서 보이는 폭의 1/500(화면 두
// 픽셀쯤)을 장치 깊이로 옮긴 것이다. 조각 깊이 z마다 여유는 z × x + y다(원근은 y가 0, 직교는 x가
// 0).
ROCKS_RENDERER_API Vec2 SimpleElementGroupMargin(const RenderView& view) noexcept;

// AddSimpleElementComposite가 더한 pass 수다.
struct SimpleElementCompositePasses {
    uint32 composites = 0;
    // 그룹 깊이 pass다(39.5f절 — 그룹을 가리는 집합이 있을 때만).
    uint32 groupDepths = 0;
};

// collection의 정점을 표시 대상의 출력 사각형에 그리는 합성 pass를 더한다(World는 장면 깊이 판정,
// Foreground는 판정 없음). Foreground에 그룹을 가리는 삼각형(SimpleElementBatch::occluders)이
// 있으면 앞에 그 삼각형의 깊이 pass를 더하고 Foreground 요소를 그 깊이와 견준다(39.5f절). 그 수집에
// 정점이 없으면 pass가 없다(수 0). 오류: 셰이더 없음 NotFound, 파이프라인·그래프 실패.
Result<SimpleElementCompositePasses>
AddSimpleElementComposite(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                          const SimpleElementCompositeInputs& inputs) noexcept;

} // namespace rocks::render
