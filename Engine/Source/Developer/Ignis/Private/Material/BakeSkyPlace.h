#pragma once

#include "BakeSkyAtmosphere.h"
#include "BakeSkyCamera.h"

// 하늘 공급이 표면 공급에 더해 읽는 자료다(Docs/Design/Ignis 14.14.4절).
namespace rocks::bake_material {

struct BakeSkyPlace {
    const BakeSkyCamera* camera = nullptr;
    const BakeSkyAtmosphere* atmosphere = nullptr;
    // 양면 재질인가다. 아니면 TwoSidedSign은 늘 1이다.
    bool isTwoSided = false;
};

} // namespace rocks::bake_material
