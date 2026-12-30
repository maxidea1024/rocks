#pragma once

#include <AbilityCues/CuePlace.h>
#include <Core/Result.h>

namespace rocks {

class SceneComponent;

namespace detail {

// 이미 붙인 component가 place대로 회전과 크기를 지키게 한다(Docs/Design/Abilities 8.4절). 지킬
// 것이 없으면 아무것도 하지 않는다. 오류: SceneComponent::SetAbsolute와 SetRelativeTransform의 것.
Result<void> KeepCuePlace(SceneComponent& component, const CuePlace& place) noexcept;

} // namespace detail
} // namespace rocks
