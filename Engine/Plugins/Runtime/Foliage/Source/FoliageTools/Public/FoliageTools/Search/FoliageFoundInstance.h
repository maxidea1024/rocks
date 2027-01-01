#pragma once

#include <Core/Math/Vector3.h>
#include <FoliageTools/Search/FoliageInstanceKey.h>

namespace rocks {

// FoliageInstanceSearch가 찾은 식생 하나다.
struct FoliageFoundInstance {
    FoliageInstanceKey key;
    // 월드 cm다.
    Vec3d position{};
};

} // namespace rocks
