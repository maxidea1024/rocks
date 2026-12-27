#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커브 읽기 노드의 속성이다(Docs/Design/AnimationGraph 13.4절).
ROCKS_STRUCT()
struct AnimationCurveProperties {
    ROCKS_GENERATED_BODY()

    // FloatCurveAsset의 id다.
    ROCKS_PROPERTY() Guid curve;
};

} // namespace rocks
