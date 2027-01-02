#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::render {

class RenderGraph;
struct PolyteSettings;
struct PolyteTessellateInputs;

// 줄마다의 변위 값(RGBA32Float — Shared/PolyteTessellationLayout.h)을 올린다. 변위 표면을 나누는 두
// 길(PolyteTessellateGpu, PolytePatchSplitGpu)이 함께 쓴다. 변위가 없는 줄은 아무도 읽지 않는다.
// 줄을 함께 쓰면(sharedRows) view마다의 값이 아니라 거리 1 cm에 있는 1 cm가 픽셀 하나인 view의 값을
// 두고, 셰이더가 자기 view의 값으로 바꾼다(PolyteDisplacementTable.rsh의 PolyteDisplacementInView).
// 오류: 할당·그래프 실패.
Result<GraphBufferView> UploadPolyteDisplacement(RenderGraph& graph, uint32 rows,
                                                 const PolyteSettings& settings,
                                                 const PolyteTessellateInputs& inputs) noexcept;

} // namespace rocks::render
