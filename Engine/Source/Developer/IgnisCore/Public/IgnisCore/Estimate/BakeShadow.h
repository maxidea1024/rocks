#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 그림자 광선의 결과다. 막혔으면 transmittance가 0이다.
struct BakeShadow {
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
    // 반투명 층이 BakeMaxLayers를 넘어 막힘으로 쳤다(IGN022로 센다).
    bool isOverflow = false;
};

} // namespace rocks::ignis
