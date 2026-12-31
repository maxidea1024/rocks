#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationPinType.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeShape.h>

namespace rocks {

class AnimationGraphCatalog;

} // namespace rocks

namespace rocks::editor {

class GraphVisualRegistry;

// 핀과 그 연결선의 색이다(UE GraphEditorSettings의 핀 색, 자세는 UAnimationGraphSchema의 흰색).
LinearColor AnimationGraphPinColor(AnimationPinType type) noexcept;

// 노드 제목의 색이다(UE UAnimGraphNode 클래스들의 GetNodeTitleColor). 따로 정하지 않은 자세 노드는
// 검정이고 값 노드는 순수 함수의 색이다. 게임이 더한 노드도 이 규칙을 따른다.
LinearColor AnimationGraphTitleColor(const AnimationNodeType& type) noexcept;

// 노드의 꼴이다. 상태 기계의 노드는 테두리 노드와 연결 노드이고, 나머지는 보통 상자다
// (Docs/Design/AnimationGraph 25.2절).
GraphNodeShape AnimationGraphNodeShape(AnimationNodeKind kind) noexcept;

// catalog에 든 노드의 색과 꼴을 담은 등록부를 만든다. catalog는 등록을 마친 것이다. 오류: 할당
// 실패.
//
// 사용 예:
//   auto visuals = MakeAnimationGraphVisuals(allocator, nodes.Catalog());
//   canvas->SetVisuals(visuals.Value());
Result<SharedPtr<const GraphVisualRegistry>>
MakeAnimationGraphVisuals(Allocator& allocator, const AnimationGraphCatalog& catalog) noexcept;

} // namespace rocks::editor
