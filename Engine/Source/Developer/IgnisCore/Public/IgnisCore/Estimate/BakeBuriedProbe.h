#pragma once

#include <Base/Types.h>
#include <IgnisCore/Estimate/BakePathStart.h>

namespace rocks::ignis {

// 다른 물체에 묻혔는지 물어볼 점 하나다(BakeBackend::FindBuriedPoints).
struct BakeBuriedProbe {
    BakePathStart start;
    // BakeOpenPointSeed 값이다.
    uint32 seed = 0;
};

} // namespace rocks::ignis
