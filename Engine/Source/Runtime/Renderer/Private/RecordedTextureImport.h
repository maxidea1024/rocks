#pragma once

#include <Core/Result.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderProfileTexture.h>
#include <RenderGraph/RenderGraph.h>

// 게임 lane이 mip 수를 값으로 적어 보낸 텍스처를 그래프에 들인다(Docs/Design/TextureStreaming
// 5.7.3절). 광원의 rect 소스와 IES, profile 에셋의 텍스처, 지정 cubemap이다.
namespace rocks::render {

// texture를 들인다. mips는 적어 둔 수, slices는 배열 층이나 cube 면의 수, name은 그래프 자원의
// 이름(정적 수명)이다. 적은 뒤에 텍스처 스트리밍이 mip을 더 올렸을 수 있으므로 mip 수는 장치의 값을
// 쓴다. 적은 값과 다르다고 import가 실패하면 그 프레임의 그래프 전체가 그려지지 않는다. 오류는
// RenderGraph::ImportTexture와 같다.
//
//   auto source = ImportRecordedTexture(graph, light.texture, light.mips, 1, "LightSource");
ROCKS_RENDERER_API Result<GraphTexture> ImportRecordedTexture(RenderGraph& graph,
                                                              const RenderTextureRef& texture,
                                                              uint32 mips, uint32 slices,
                                                              const char* name) noexcept;

// 적어 둔 크기를, 장치가 지금 가진 mips개에 맞춘다. 밉을 고르는 계산이 장치의 맨 위 mip을 기준으로
// 하게 한다. mips가 0이면 그대로다.
ROCKS_RENDERER_API RenderProfileTexture WithDeviceMips(const RenderProfileTexture& recorded,
                                                       uint32 mips) noexcept;

} // namespace rocks::render
