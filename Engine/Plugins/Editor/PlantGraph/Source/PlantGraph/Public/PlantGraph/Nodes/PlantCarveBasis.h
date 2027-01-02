#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 자를 자리를 재는 법이다(Docs/Design/Foliage 15.4절 — UE ECarveBasis).
ROCKS_ENUM()
enum class PlantCarveBasis : uint8 {
    // 뿌리부터 가지를 따라 잰 길이다. 끝부터 자른다.
    LengthFromRoot,
    // 줄기를 따라 밑동부터 자르고 남은 것을 내린다.
    FromBottom,
    // 높이다. 위부터 자른다.
    Height,
    // 굵기다. 가는 것부터 자른다.
    Radius
};

} // namespace rocks::plant
