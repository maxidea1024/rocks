#pragma once

#include "PlantPreviewDirection.h"

#include <Core/Math/Vector3.h>

namespace rocks::plant {

// 점 하나의 눈의 방향들이다. PlantPreviewDirection의 번호로 읽고 None의 자리는 쓰지 않는다.
struct PlantPreviewDirections {
    Vec3 axes[PlantPreviewDirectionCount];
};

} // namespace rocks::plant
