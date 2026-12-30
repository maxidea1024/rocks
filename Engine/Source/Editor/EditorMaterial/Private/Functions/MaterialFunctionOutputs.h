#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 출력 노드가 없는 함수의 오류다(UE UpdateMaterialInfoList "Missing a function output").
inline constexpr StringView MissingFunctionOutputMessage = "Missing a function output";

// type이 함수나 레이어의 출력 노드인가다.
bool IsMaterialFunctionOutput(const NamePool& names, Name type) noexcept;
// type이 함수의 입력 노드인가다.
bool IsMaterialFunctionInput(const NamePool& names, Name type) noexcept;

// 함수의 출력 노드를 out에 담는다(앞의 내용은 지운다). 위에 있는 것이 먼저이고, 높이가 같으면
// 왼쪽이 먼저다. 접은 그래프 안의 출력은 접은 노드의 자리로 견준다. 처음 것이 창이 처음 보이는
// 출력이다 (Docs/Design/MaterialEditor 15.6절 "창" 3항). 오류: 할당 실패.
Result<void> ListMaterialFunctionOutputs(const nodegraph::GraphDocument& document,
                                         const nodegraph::GraphDocumentLayout& layout,
                                         const NamePool& names, Array<Guid>& out) noexcept;

} // namespace rocks::editor
