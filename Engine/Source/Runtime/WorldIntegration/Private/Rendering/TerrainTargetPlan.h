#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/TerrainTargetDrawing.h>
#include <World/Terrain/SceneTerrainTarget.h>
#include <WorldIntegration/Textures/RenderTargetSource.h>

namespace rocks {

// wanted를 target에 그리는 목록을 out에 만든다(Docs/Design/Terrain 17.9.5절 "계획"). 순수 함수다.
// textures는 wanted.sources와 같은 순서의 렌더 텍스처다(없는 layer는 null).
//
// - 대상의 층마다 지우는 색 하나, 층과 겹치는 component마다 그리기 하나를 만든다. 겹치지 않는
//   component와, 그 층에 그릴 layer가 하나도 없는 component는 뺀다.
// - 이웃 component가 없는 쪽은 끝 정점에서 반 칸 넓힌다. 대각선에만 이웃이 있는 모서리는 그 이웃의
//   것이다.
//
// 오류(out은 쓰지 않는다): 17.9.3절 표의 InvalidArgument(범위, 형식, 차원, 모자란 채널), 목록의
// 수나 순서가 맞지 않음, 할당 실패 OutOfMemory.
//
// 사용 예:
//   render::TerrainTargetDrawing drawing(allocator);
//   if (auto planned = PlanTerrainTarget(wanted, target, textures.View(), drawing);
//       !planned) { return planned; }
Result<void> PlanTerrainTarget(const SceneTerrainTarget& wanted,
                               const RenderTargetWriteTarget& target,
                               Span<const render::RenderHandle> textures,
                               render::TerrainTargetDrawing& out) noexcept;

} // namespace rocks
