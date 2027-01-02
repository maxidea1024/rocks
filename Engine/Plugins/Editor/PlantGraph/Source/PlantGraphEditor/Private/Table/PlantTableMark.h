#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::plant {

// 미리보기에서 밝힐 선이나 점이다. start와 end가 같으면 점이다.
struct PlantTableMark {
    Vec3 start;
    Vec3 end;
};

} // namespace rocks::plant
