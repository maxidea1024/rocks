#pragma once

#include <Core/Text/StringView.h>

namespace rocks::material {

// 종류가 type인 노드가 custom 출력 노드인지다(Docs/Design/MaterialSystem 6.11절 MS2d3 — UE
// UMaterialExpressionCustomOutput). 이런 노드는 어디에도 이어지지 않아도 결과에 쓰인다.
//
// 사용 예:
//   if (IsMaterialCustomOutputNode("Material.TangentOutput")) { ... }
ROCKS_MATERIALCOMPILER_API bool IsMaterialCustomOutputNode(StringView type) noexcept;

} // namespace rocks::material
