#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

struct GraphNodePrepareArgs;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 핀과 성분의 연결까지 채운 Convert 노드를 만드는 항목이다(Docs/Design/MaterialEditor 15.9절 — UE
// UMaterialExpressionConvert::RegisterAdditionalMenuActions). "Make Vector2"부터 "Make Vector4"는
// Scalar 입력들을 벡터 하나로 모으고, "Break Float2"부터 "Break Float4"는 벡터 하나를 나눈다.

// convert(Convert 노드 종류의 항목)와 같은 분류로 여섯 항목을 out에 더한다. 항목의 hostItem이
// FillNewConvert에 어느 것인지 알린다. 오류: 할당 실패.
//
// 사용 예:
//   if (entry.nodeType == convertType) {
//       (void)AppendMaterialConvertEntries(entry, entries);
//   }
Result<void> AppendMaterialConvertEntries(const nodegraph::GraphActionEntry& convert,
                                          Array<nodegraph::GraphActionEntry>& out) noexcept;

// 새 노드가 Convert이고 hostItem이 위의 항목이면 properties를 그 핀과 연결로 바꾸고 참을 준다
// (GraphCanvas::SetNodePrepare의 처리기가 부른다). 다른 노드와 항목은 그대로 두고 거짓이다. 오류:
// 속성 Record 오류, 할당 실패.
Result<bool> FillNewConvert(Allocator& allocator, const material::MaterialNodeCatalog& catalog,
                            const nodegraph::GraphNodePrepareArgs& args,
                            Array<uint8>& properties) noexcept;

// query의 첫 끈 핀과 이을 수 있는 항목만 entries에서 골라 out에 더한다. 끈 핀이 없으면 모두다.
// entries는 AppendMaterialConvertEntries의 것이다. 오류: CheckGraphAction의 오류, 할당 실패.
Result<void> AppendConnectableConvertEntries(Allocator& allocator,
                                             const material::MaterialNodeCatalog& catalog,
                                             const nodegraph::GraphMenuQuery& query,
                                             Span<const nodegraph::GraphActionEntry> entries,
                                             Array<nodegraph::GraphActionEntry>& out) noexcept;

} // namespace rocks::editor
