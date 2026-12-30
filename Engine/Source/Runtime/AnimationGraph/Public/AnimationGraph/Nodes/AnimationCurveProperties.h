#pragma once

#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 커브 읽기 노드의 속성이다(Docs/Design/AnimationGraph 13.4절).
ROCKS_STRUCT()
struct AnimationCurveProperties {
    ROCKS_GENERATED_BODY()

    // FloatCurveAsset의 id다.
    ROCKS_PROPERTY(Edit, Category = "Curve", AllowedTypes = "rocks::FloatCurveAsset")
    AssetId curve{};
};

} // namespace rocks
