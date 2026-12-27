#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderGraph/RenderGraph.h>

// 렌더 그래프 안의 텍스처 일부 복사다(Docs/Design/VirtualTexture 4.1절). 텍스처 전체의 복사는
// Copy pass에서 CommandContext::CopyTexture를 부른다.
namespace rocks::render {

// source의 사각형들을 destination의 자리에 옮기는 Copy pass 하나를 넣는다(차례대로 복사한다).
// 사각형이 닿는 mip·slice만 원본은 CopySource, 대상은 CopyDestination으로 선언한다. 대상의 나머지
// 내용과 다른 mip·slice는 그대로다. 그래프가 만든 대상이면 앞서 쓴 pass도 살아남는다. regions는
// 그래프가 복사하므로 부른 뒤 놓아도 된다. name은 정적 수명이다(AddPass와 같다).
// 오류: regions가 비었음·두 텍스처가 같음 InvalidArgument(그래프에 아무것도 남기지 않는다),
// OutOfMemory, 그래프의 검증 오류. 사각형과 형식의 규칙(CheckTextureCopyRegion)은 실행할 때 장치가
// 본다. 어기면 다른 복사 명령과 같이 복사가 일어나지 않는다. 직렬
// 기록은 Error 로그를 남기고 이어 가고, 병렬 기록은 재생에서 그래프 실행이 그 오류로 끝난다. 부르는
// 쪽이 사각형을 미리 맞춰 넣어야 한다.
//
// 사용 예(압축한 타일을 풀 텍스처의 자리에 넣는다):
//   graphics::TextureCopyRegion region;
//   region.destinationOffset = IntVec2(tile.x, tile.y);
//   region.size = IntVec2(blocksPerTile, blocksPerTile);
//   AddCopyTextureRegionPass(graph, TileCopyName, pool, blocks, Span(&region, 1));
ROCKS_RENDERGRAPH_API Result<GraphPass>
AddCopyTextureRegionPass(RenderGraph& graph, TraceScopeName& name, GraphTexture destination,
                         GraphTexture source,
                         Span<const graphics::TextureCopyRegion> regions) noexcept;

} // namespace rocks::render
