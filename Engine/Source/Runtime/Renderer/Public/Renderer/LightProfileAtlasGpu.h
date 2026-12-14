#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightProfileAtlas.h>

// 광원 profile atlas의 그래프 쪽이다(Docs/Design/Renderer 32.14.6절 RS9e3 — UE IESTextureManager
// AddSlotsPassPS·IESAtlas.usf SHADER_ADD_TEXTURE_PS). slice마다 raster pass 하나로 채운다: slice
// 0은 올린 LTC 표(RectLightLtc.h — 64 × 128)를 끝 texel로 잘라 Load한 값, slice 1부터는 IES
// profile을 texel 중심 UV로 bilinear clamp 표본한 .x(음수·NaN은 0).
//
// 사용 예(엔진 집합을 열 때 한 번, 배치가 바뀐 프레임에 한 번):
//   render::LightProfileAtlasShaders atlasShaders;
//   render::OpenLightProfileAtlas(allocator, engineSet, atlasShaders);
//   auto atlas = graph.CreateTexture(render::LightProfileAtlasTextureDesc(layout),
//   "LightProfileAtlas"); render::AddLightProfileAtlasPasses(graph, cache, engineSet, atlasShaders,
//   layout, ltcTable,
//                                      atlas.Value());
namespace rocks::render {

// 열린 채우기 셰이더다.
struct LightProfileAtlasShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 fillEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> fillMap;
};

// 엔진 집합에서 채우기 셰이더를 연다. 실패: 집합에 LightProfileAtlasFillPixel이 없음 NotFound —
// 로그 없음, 그 밖(FullscreenTriangleVertex 없음, 자원 지도 실패)은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenLightProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                                      LightProfileAtlasShaders& out) noexcept;

// 배치의 atlas 텍스처 desc다(2D 배열 한 변 layout.resolution, 층 layout.SliceCount(), mip 1,
// LightProfileAtlasFormat, 렌더 대상 + 표본).
ROCKS_RENDERER_API graphics::TextureDesc
LightProfileAtlasTextureDesc(const LightProfileAtlasLayout& layout) noexcept;

// atlas를 채우는 pass들을 넣는다. ltcTable은 LTC 표 그래프 텍스처(LtcTableSize ×
// LtcTableTextureHeight LtcTableFormat)이고 IES 원천은 source handle을 import한다(GPU mip 수 =
// source.mips). 실패: 열지 않은 셰이더·한 변 0·null 텍스처 InvalidArgument, 그래프 arena·파이프라인
// 오류.
ROCKS_RENDERER_API Result<void> AddLightProfileAtlasPasses(RenderGraph& graph, PipelineCache& cache,
                                                           ShaderSet& shaders,
                                                           const LightProfileAtlasShaders& opened,
                                                           const LightProfileAtlasLayout& layout,
                                                           GraphTexture ltcTable,
                                                           GraphTexture atlas) noexcept;

// atlas의 bilinear clamp sampler다(LTC 표 — UE GGXLTCMat sampler, IES — UE IESAtlasSampler
// SharedBilinearClampedSampler).
ROCKS_RENDERER_API graphics::SamplerDesc LightProfileAtlasSampler() noexcept;

} // namespace rocks::render
