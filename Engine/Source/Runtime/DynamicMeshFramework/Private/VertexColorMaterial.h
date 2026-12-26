#pragma once

#include <Object/AssetId.h>

namespace rocks::detail {

// 정점 색을 그대로 보이는 엔진 머티리얼 `/Engine/Materials/M_VertexColor`의 고정
// AssetId다(Docs/Design/DynamicMesh 6.4·6.6절). 다시 임포트해도 바꾸지 않는다.
inline constexpr AssetId VertexColorMaterialId{Guid{0xb954623906024339ull, 0x843c30b748eb1464ull}};

} // namespace rocks::detail
