#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderResourceMap.h>
#include <RenderBase/ShaderSet.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/ToonProfileAtlas.h>

// toon profile atlas의 그래프 쪽이다(Docs/Design/ToonShading 5절). slice마다 raster pass 하나로
// ramp·숫자 행을 옮기고 패턴 타일을 표본한다. 읽을 패턴 texture가 하나도 없으면 CPU가 만든 값을
// 그대로 올린다(셰이더가 필요 없다).
//
// 사용 예(엔진 집합을 열 때 한 번, 내용이 바뀐 프레임에 한 번):
//   render::ToonProfileAtlasShaders atlasShaders;
//   render::OpenToonProfileAtlas(allocator, engineSet, atlasShaders);
//   auto atlas = render::AddToonProfileAtlas(graph, cache, engineSet, &atlasShaders,
//                                            renderer.ToonProfiles(), sources.View(), 64);
namespace rocks::render {

struct ToonProfileAtlasShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 fillEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> fillMap;
};

// 엔진 집합에서 채우기 셰이더를 연다. 오류: 집합에 ToonProfileAtlasFillPixel이 없음 NotFound(로그
// 없음), 그 밖은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenToonProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                                     ToonProfileAtlasShaders& out) noexcept;

// profile 표 전체를 담은 atlas 텍스처를 만든다(2D 배열, 층 = table.RowCount()). sources는 slice마다
// 읽을 패턴 texture이고 수가 행 수와 같아야 한다. opened가 null이면 패턴 없이(세기 0) 만든다. 오류:
// InvalidArgument(sources 수, resolution), 그래프·파이프라인·할당 실패.
ROCKS_RENDERER_API Result<GraphTexture>
AddToonProfileAtlas(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                    const ToonProfileAtlasShaders* opened, const RenderToonProfileTable& table,
                    Span<const ToonProfileAtlasSource> sources, uint32 resolution) noexcept;

// atlas를 읽는 sampler다(bilinear clamp).
ROCKS_RENDERER_API graphics::SamplerDesc ToonProfileAtlasSampler() noexcept;

} // namespace rocks::render
