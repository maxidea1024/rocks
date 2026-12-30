#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotMap.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/DeferredLightingGpu.h>

// 물 반사 합성 pass의 그래프 쪽이다(Docs/Design/Renderer 32.13절 RS9d3c — UE
// RenderSingleLayerWaterReflections의 합성 PS). 엔진 셰이더 FullscreenTriangleVertex·
// SingleLayerWaterCompositePixel로 Deferred view의 물 픽셀에 반사 × EnvBRDF × 물가 페이드를
// 가산한다(블렌드 One·SrcAlpha, RGB — 물 위 카메라의 투과 평균 α는 1). RendererGpu가 Deferred
// view마다 물 pass 뒤에 넣는다.
//
// 사용 예(엔진 집합을 열 때 한 번, 물이 있는 Deferred view마다 pass 하나):
//   render::SingleLayerWaterCompositeShaders composite;
//   render::OpenSingleLayerWaterComposite(allocator, engineSet, slots, composite);
//   render::AddSingleLayerWaterCompositePass(graph, cache, engineSet, composite, lighting,
//   depthWithoutWater);
namespace rocks::render {

// 열린 합성 pass 셰이더다.
struct SingleLayerWaterCompositeShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 pixelEntry = NoShaderSetEntry;
    SharedConstantSlotMap slotMap;
    UniquePtr<ShaderResourceMap> resourceMap;
};

// 엔진 집합에서 합성 pass 셰이더를 연다. 실패: 집합에 SingleLayerWaterCompositePixel이
// 없음(Deferred를 쿠킹하지 않음) NotFound — 로그 없음, FullscreenTriangleVertex가 없거나 공유
// 상수·자원 지도를 만들 수 없음은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void>
OpenSingleLayerWaterComposite(Allocator& allocator, ShaderSet& shaders,
                              const SharedConstantSlotTable& slots,
                              SingleLayerWaterCompositeShaders& out) noexcept;

// view 하나의 합성 pass를 넣는다. lighting은 조명 pass 입력과 같은 자원(장면 색·물까지 그린
// 깊이·GBuffer A·B·C·광원·sky·capture·공유 상수 — gbufferD·화면 AO는 읽지 않는다)이고
// depthWithoutWater는 물 pass 앞 깊이 복사본(R32Float)이다. lighting.screenSpaceReflections는
// 수면의 SSR(32.13.5절 RS9d3d)이고, 그리지 않은 view는 CreateScreenSpaceReflectionsEmptyTexture의
// 1×1 0이다. 실패: 열지 않은 셰이더·공유 상수 없음·물 없는 깊이 없음·SSR 자리 없음 InvalidArgument,
// 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void>
AddSingleLayerWaterCompositePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                 const SingleLayerWaterCompositeShaders& opened,
                                 const DeferredLightingInputs& lighting,
                                 GraphTexture depthWithoutWater) noexcept;

} // namespace rocks::render
