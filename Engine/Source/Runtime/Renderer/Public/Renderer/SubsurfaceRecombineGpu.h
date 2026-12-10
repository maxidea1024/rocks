#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>

// SubsurfaceProfile 재합성 pass의 그래프 쪽이다(Docs/Design/Renderer 32.6.13절 RS9b2b — UE
// AddSubsurfacePass의 Bypass 갈래). 엔진 셰이더 FullscreenTriangleVertex·SubsurfaceRecombinePixel로
// 조명 pass 뒤 SceneColor를 읽어 새 SceneColor에 쓴다: profile 픽셀은 확산 몫(알파의 산란 휘도
// 비율)에 저장 base color를 곱하고 알파를 0으로, 나머지 픽셀은 그대로 옮긴다. RendererGpu가 산란 켬
// Deferred view(RenderView::subsurfaceScattering)의 shading model mask에 profile 모델이 있을 때
// 조명 pass 바로 뒤에 넣고, 그 뒤 pass는 새 SceneColor를 쓴다.
//
// 사용 예(엔진 집합을 열 때 한 번, view마다 pass 하나):
//   render::SubsurfaceRecombineShaders shaders;
//   (void)render::OpenSubsurfaceRecombine(allocator, engineSet, shaders);
//   auto recombined = render::AddSubsurfaceRecombinePass(graph, cache, engineSet, shaders, inputs);
//   if (recombined) { output.sceneColor = recombined.Value(); }
namespace rocks::render {

// 열린 재합성 pass 셰이더다.
struct SubsurfaceRecombineShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> resourceMap;
};

// view 하나의 재합성 입력이다(그래프 자원 — 같은 그래프의 것).
struct SubsurfaceRecombineInputs {
    // 조명 pass 뒤 SceneColor(알파 = 산란 휘도 × preExposure)와 GBuffer B·C다.
    GraphTexture sceneColor;
    GraphTexture gbufferB;
    GraphTexture gbufferC;
    // 새 SceneColor 크기(원래 SceneColor와 같은 extent)와 view 사각형(픽셀)이다.
    IntVec2 extent;
    IntVec2 viewRectMin;
    IntVec2 renderSize;
};

// 엔진 집합에서 재합성 pass 셰이더를 연다. 실패: 집합에 SubsurfaceRecombinePixel이 없음(렌더 경로
// 집합에 Deferred가 없는 쿠킹) NotFound — 로그 없음(호출자가 재합성이 필요한 view를 만날 때
// 알린다), FullscreenTriangleVertex가 없거나 자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSubsurfaceRecombine(Allocator& allocator, ShaderSet& shaders,
                                                        SubsurfaceRecombineShaders& out) noexcept;

// view 하나의 재합성 pass를 넣고 새 SceneColor를 돌려준다(RendererSceneColorFormat·1표본·extent,
// clear RendererSceneColorClear 뒤 view 사각형만 쓴다 — 밖은 clear 값). 실패: 셰이더가 열리지 않음
// InvalidArgument, 그래프 텍스처·arena·파이프라인 오류(그래프 오류로도 남는다).
ROCKS_RENDERER_API Result<GraphTexture>
AddSubsurfaceRecombinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                           const SubsurfaceRecombineShaders& opened,
                           const SubsurfaceRecombineInputs& inputs) noexcept;

} // namespace rocks::render
