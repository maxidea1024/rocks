#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Points From Chain 노드의 속성이다(Docs/Design/ControlRig 15.5절).
ROCKS_STRUCT()
struct RigPointsFromChainProperties {
    ROCKS_GENERATED_BODY()

    // 마지막 요소를 첫 요소에 이은 곡선에서 읽는다. Make Spline의 Closed와 같게 둔다.
    ROCKS_PROPERTY(Edit, Category = "Points", DisplayName = "Closed")
    bool isClosed = false;
};

} // namespace rocks
