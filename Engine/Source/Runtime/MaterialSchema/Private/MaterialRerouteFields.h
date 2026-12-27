#pragma once

#include <Core/Text/StringView.h>

namespace rocks::material {

// 재경유 선언의 이름과 색 필드다(UE UMaterialExpressionNamedRerouteDeclaration Name·NodeColor).
inline constexpr StringView RerouteNameField = "name";
inline constexpr StringView RerouteColorField = "nodeColor";

} // namespace rocks::material
