#pragma once

#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::render {

class RenderGraph;

// 가림을 보지 않는 단계에서 셰이더의 HZB 자리만 채우는 1×1 텍스처를 이 그래프에 만든다.
// 오류: 할당·그래프 기록 실패.
Result<GraphTextureView> MakePolyteNoHzb(RenderGraph& graph) noexcept;

} // namespace rocks::render
