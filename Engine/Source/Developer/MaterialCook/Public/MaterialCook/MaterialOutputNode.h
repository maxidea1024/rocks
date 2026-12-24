#pragma once

#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// document가 번역할 수 있는 모양인지다: Material 도메인이고 주 그래프에 결과 노드(Material
// Output)가 있다. 새로 만든 빈 그래프는 아니다. TranslateMaterial은 이 경우를 내부 오류와 같은
// InvalidArgument로 돌려주므로, 저장하지 않은 그래프를 번역하는 쪽은 먼저 이것을 본다. names는
// 문서 Name이 속한 pool이다.
//
// 사용 예:
//   if (!HasMaterialOutput(material.graph, *registry.Names())) { /* 번역하지 않는다 */ }
ROCKS_MATERIALCOOK_API bool HasMaterialOutput(const nodegraph::GraphDocument& document,
                                              const NamePool& names) noexcept;

} // namespace rocks
