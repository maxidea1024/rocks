#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Alpha Interpolate 노드의 속성이다(Docs/Design/ControlRig 14.3절). 켠 것의 핀만 생긴다.
ROCKS_STRUCT()
struct RigAlphaInterpolateProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 값을 Source의 범위에서 Target의 범위로 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Alpha", DisplayName = "Map Range")
    bool mapsRange = false;
    // 켜면 결과를 범위 안으로 자른다.
    ROCKS_PROPERTY(Edit, Category = "Alpha", DisplayName = "Clamp")
    bool clampsResult = false;
    // 켜면 결과가 천천히 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Alpha", DisplayName = "Interpolate")
    bool interpolatesResult = false;
};

} // namespace rocks
