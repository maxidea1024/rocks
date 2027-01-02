#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 그림의 픽셀 수다. 둘 다 1 이상이다.
struct PlantImageSize {
    uint32 width = 0;
    uint32 height = 0;
};

} // namespace rocks::plant
