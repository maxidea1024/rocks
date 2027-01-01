#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>

namespace rocks::graph_view_bench {

// 노드 nodeCount개 그래프에서 도는 그래프, 노드의 표시, 툴팁의 작은 그림을 재서 쓴다
// (Docs/Design/NodeGraph 11.4.16절의 표). 글, 표시, 툴팁이 실제로 나오지 않았으면 거짓이다.
bool MeasureLive(Allocator& allocator, uint32 nodeCount) noexcept;

} // namespace rocks::graph_view_bench
