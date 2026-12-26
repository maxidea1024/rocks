#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct MaterialLayerStackView;
struct TypeSchema;

} // namespace rocks

namespace rocks::nodegraph {

class NodePropertyWriter;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 레이어 노드의 종류다. 머티리얼은 둘 가운데 하나만, 하나만 가질 수 있다.
inline constexpr StringView AttributeLayersNodeTypeName = "Material.AttributeLayers";
inline constexpr StringView LayerStackNodeTypeName = "Material.LayerStack";

// 레이어 노드의 속성에 stack을 defaultLayers로 쓴다. 링크 상태와 지운 부모 레이어는 노드에 자리가
// 없어 버린다. 읽기는 ReadMaterialLayerStack이다. 오류: 할당 실패, NodePropertyWriter의 오류.
Result<void> WriteMaterialNodeLayers(Allocator& allocator, const MaterialLayerStackView& stack,
                                     nodegraph::NodePropertyWriter& out) noexcept;

// 레이어 노드의 속성 record에서 레이어만 stack의 것으로 바꾼 새 record다. schema는 노드 종류의
// 속성이다. 오류: record를 읽지 못함(NodePropertyReader의 오류), 위의 오류.
//
// 사용 예:
//   auto bytes = ReplaceMaterialNodeLayers(allocator, node.properties.bytes.View(),
//                                          definition->propertiesSchema(), stack);
Result<Array<uint8>> ReplaceMaterialNodeLayers(Allocator& allocator, Span<const uint8> record,
                                               const TypeSchema& schema,
                                               const MaterialLayerStackView& stack) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
