#pragma once

#include <Base/Compiler.h>

namespace rocks {

class PrimitiveComponent;

// component가 렌더 장면에 행을 가져야 하는가다(Docs/Design/Renderer 26.7절 — UE
// ShouldComponentAddToScene). 보이거나, 숨었지만 그림자를 드리우거나(castHiddenShadow), 숨었지만
// 간접 조명에 기여해야 하고(렌더 대기가 아닐 때), World의 렌더 장면에 연결이 있어야 한다. 연결이
// 나중에 붙으면 장면이 모든 Render 상태를 다시 만들게 하므로 그때 다시 묻는다. 메시와 효과
// 컴포넌트가 함께 쓴다.
//
// 사용 예(WantsSystemState(Render)):
//   return WantsRenderScenePrimitive(*this);
ROCKS_WORLDINTEGRATION_API bool
WantsRenderScenePrimitive(const PrimitiveComponent& component) noexcept;

} // namespace rocks
