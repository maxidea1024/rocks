#include "KeepCuePlace.h"

#include <Core/Math/Transform.h>
#include <World/SceneComponent.h>

namespace rocks::detail {

Result<void> KeepCuePlace(SceneComponent& component, const CuePlace& place) noexcept {
    if (place.parent.IsNull() || (!place.keepsRotation && !place.keepsScale)) {
        return Result<void>::Success();
    }

    // 켠 성분은 상대 값이 곧 월드 값이다.
    Transform relative = component.RelativeTransform();
    if (place.keepsRotation) {
        relative.rotation = place.transform.rotation;
    }

    if (place.keepsScale) {
        relative.scale = place.transform.scale;
    }

    if (auto set = component.SetAbsolute(false, place.keepsRotation, place.keepsScale); !set) {
        return set;
    }

    return component.SetRelativeTransform(relative);
}

} // namespace rocks::detail
