#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 씨앗을 흩는 바닥의 모양이다(Docs/Design/Foliage 15.4절).
ROCKS_ENUM()
enum class PlantScatterShape : uint8 {
    // 반지름이 radius인 원이다.
    Circle,
    // 한 변이 radius의 두 배인 네모다.
    Square
};

} // namespace rocks::plant
