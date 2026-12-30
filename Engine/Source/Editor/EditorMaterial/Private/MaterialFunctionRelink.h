#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/GraphEditing/GraphNodePropertyEdit.h>
#include <MaterialSchema/MaterialNodeCatalog.h>

namespace rocks::editor {

// 함수가 바뀐 호출 노드의 연결을 새 핀으로 옮긴다(Docs/Design/MaterialEditor 9.2절 MEN7a — UE
// UMaterialExpressionMaterialFunctionCall::SetMaterialFunctionEx). 이름이 같은 핀끼리 잇고 나머지는
// 끊는다. calls는 change.nodes 가운데 함수를 바꾼 노드의 색인이고, 그 properties에는 이미 새 핀
// 목록이 있어야 한다. 호출 노드끼리 이어져 있어도 한 번에 맞춘다.
//
// UE처럼 타입은 보지 않는다. 이름이 같고 타입이 다르면 연결은 남고 번역이 진단한다.
//
// 사용 예:
//   // calls는 이번 편집에서 함수가 바뀐 노드의 색인이다.
//   if (auto moved = RelinkMaterialFunctionCalls(allocator, names, change, calls); !moved) { ... }
//
// 오류: 속성 Record를 읽지 못함, 핀 키 intern, 할당 실패.
Result<void> RelinkMaterialFunctionCalls(Allocator& allocator, NamePool& names,
                                         GraphNodePropertyChange& change,
                                         Span<const usize> calls) noexcept;

} // namespace rocks::editor
