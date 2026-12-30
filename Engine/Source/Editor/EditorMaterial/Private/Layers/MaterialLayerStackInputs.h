#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <MaterialSchema/MaterialNodeCatalog.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>

// Layer Stack 노드의 입력 사본(layerInputs)을 쓸 수 있는 레이어와 혼합 함수에 맞춘다
// (Docs/Design/MaterialEditor 15.9절 — UE UMaterialExpressionLayerStack::ResolveLayerInputs).
namespace rocks::editor {

// definition이 Layer Stack인지다.
bool IsLayerStackNode(const material::MaterialNodeDefinition& definition) noexcept;

// Layer Stack의 properties가 고른 쓸 수 있는 레이어와 혼합을 차례로 out에 담는다(먼저 비운다). 빈
// 칸과 겹친 것은 뺀다. 오류: 속성 Record 오류, 할당 실패.
Result<void> ReadLayerStackFunctions(Allocator& allocator, Span<const uint8> properties,
                                     Array<AssetId>& out) noexcept;

// properties의 입력을 available(함수들의 입력 — CollectLayerStackInputs)에 맞춘다. 있던 것은
// 남기고, 없어진 것은 빼고, 새것을 더한 뒤 종류와 이름 순으로 둔다. 더하거나 뺀 것이 없으면
// 거짓이고 properties는 그대로다(순서도 그대로 — UE와 같다). 실패해도 그대로다. 오류: 속성 Record
// 오류, 입력 수가 필드 상한을 넘음 CapacityExceeded, 할당 실패.
//
// 사용 예:
//   Array<LayerStackInput> available(allocator);
//   ... 함수마다 CollectLayerStackInputs(..., available) ...
//   auto changed = UpdateLayerStackInputs(allocator, names, available.View(), properties);
Result<bool> UpdateLayerStackInputs(Allocator& allocator, NamePool& names,
                                    Span<const material::LayerStackInput> available,
                                    Array<uint8>& properties) noexcept;

// 노드로 들어오는 incoming 가운데 properties의 입력 핀에 닿지 않는 것을 out 뒤에 더한다. UE처럼
// 입력이 없어지면 연결도 끊는다. 오류: 핀을 만들 수 없음, 할당 실패.
Result<void> AppendLostLayerStackEdges(Allocator& allocator, NamePool& names,
                                       const material::MaterialNodeDefinition& definition,
                                       Span<const uint8> properties,
                                       Span<const nodegraph::GraphEdge> incoming,
                                       Array<nodegraph::GraphEdge>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
