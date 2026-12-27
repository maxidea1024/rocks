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
#include <Renderer/SpecularProfileAtlas.h>

// specular profile atlas의 그래프 쪽이다(Docs/Design/LayeredSurface 12.3절). slice마다 raster pass
// 하나로 직접광 표와 환경광 표를 만든다. 살아 있는 profile이 없으면 흰 slice를 그대로
// 올린다(셰이더가 필요 없다).
//
// 사용 예(엔진 집합을 열 때 한 번, 내용이 바뀐 프레임에 한 번):
//   render::SpecularProfileAtlasShaders atlasShaders;
//   render::OpenSpecularProfileAtlas(allocator, engineSet, atlasShaders);
//   auto atlas = render::AddSpecularProfileAtlas(graph, cache, engineSet, &atlasShaders,
//                                                renderer.SpecularProfiles(), textures.View(), 64);
namespace rocks::render {

struct SpecularProfileAtlasShaders {
    uint32 vertexEntry = NoShaderSetEntry;
    uint32 fillEntry = NoShaderSetEntry;
    UniquePtr<ShaderResourceMap> fillMap;
};

// 엔진 집합에서 채우기 셰이더를 연다. 오류: 집합에 SpecularProfileAtlasFillPixel이 없음
// NotFound(로그 없음), 그 밖은 Log Error와 그 오류다.
ROCKS_RENDERER_API Result<void> OpenSpecularProfileAtlas(Allocator& allocator, ShaderSet& shaders,
                                                         SpecularProfileAtlasShaders& out) noexcept;

// profile 표 전체를 담은 atlas 텍스처를 만든다(2D 배열, 층 = table.RowCount()). textures는
// slice마다 읽을 원본 텍스처(없으면 null — 곡선을 쓴다)이고 수가 행 수와 같아야 한다. opened가
// null이면 모든 slice가 흰색이다(부르는 쪽이 알린다). 오류: InvalidArgument(textures 수,
// resolution), 그래프·파이프라인·할당 실패.
ROCKS_RENDERER_API Result<GraphTexture>
AddSpecularProfileAtlas(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                        const SpecularProfileAtlasShaders* opened,
                        const RenderSpecularProfileTable& table,
                        Span<const RenderTextureRef> textures, uint32 resolution) noexcept;

} // namespace rocks::render
