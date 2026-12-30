#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RectLightAtlas.h>

// rect light source texture atlas의 그래프 쪽이다(Docs/Design/Renderer 32.14.5절 RS9e2c — UE
// RectLightTextureManager AddSlotsPass·FilterSlotsPass). 배치(RectLightAtlasLayout)대로 슬롯마다 원
// texture를 mip 0에 그리고(RectLightAtlasFillPixel) mip 1부터 슬롯 최대 mip까지 앞 mip의 2×2 상자
// 평균을 그린다(RectLightAtlasFilterPixel). 슬롯이 닿지 않는 mip은 0으로 지운다.
//
// 사용 예(엔진 집합을 열 때 한 번, 배치가 바뀐 프레임에 한 번):
//   render::RectLightAtlasShaders atlasShaders;
//   render::OpenRectLightAtlas(allocator, engineSet, atlasShaders);
//   auto atlas = graph.CreateTexture(render::RectLightAtlasTextureDesc(layout), "RectLightAtlas");
//   render::AddRectLightAtlasPasses(graph, cache, engineSet, atlasShaders, layout, atlas.Value());
namespace rocks::render {

// 열린 채우기·필터 셰이더다.
struct RectLightAtlasShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 fillEntry = NoShaderSetEntry;
    uint32 filterEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> fillMap;
    UniquePtr<ShaderResourceMap> filterMap;
};

// 엔진 집합에서 채우기·필터 셰이더를 연다. 실패: 집합에 RectLightAtlasFillPixel이 없음 NotFound —
// 로그 없음, 그 밖(필터·FullscreenTriangleVertex 없음, 자원 지도 실패)은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenRectLightAtlas(Allocator& allocator, ShaderSet& shaders,
                                                   RectLightAtlasShaders& out) noexcept;

// 배치의 atlas 텍스처 desc다(한 변 정사각, mip 수 layout.mipCount, RectLightAtlasFormat, 렌더 대상
// + 표본).
ROCKS_RENDERER_API graphics::TextureDesc
RectLightAtlasTextureDesc(const RectLightAtlasLayout& layout) noexcept;

// atlas(RectLightAtlasTextureDesc로 만든 그래프 텍스처)를 채우는 pass들을 넣는다. 원 texture는
// slot의 handle을 import한다. mip 수는 보낸 뒤에 스트리밍이 바꿀 수 있어 장치의 값을 쓴다. 실패:
// 열지 않은 셰이더·빈 배치 InvalidArgument, 그래프 arena·파이프라인 오류.
ROCKS_RENDERER_API Result<void> AddRectLightAtlasPasses(RenderGraph& graph, PipelineCache& cache,
                                                        ShaderSet& shaders,
                                                        const RectLightAtlasShaders& opened,
                                                        const RectLightAtlasLayout& layout,
                                                        GraphTexture atlas) noexcept;

// atlas의 trilinear clamp sampler다(UE View.SharedTrilinearClampedSampler).
ROCKS_RENDERER_API graphics::SamplerDesc RectLightAtlasSampler() noexcept;

} // namespace rocks::render
