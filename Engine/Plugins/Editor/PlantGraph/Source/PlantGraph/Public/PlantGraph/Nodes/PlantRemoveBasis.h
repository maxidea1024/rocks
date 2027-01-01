#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 가지를 뺄지 정하는 값이다(Docs/Design/Foliage 15.4절 — UE ERemoveBranchesBasis).
ROCKS_ENUM()
enum class PlantRemoveBasis : uint8 {
    // 길이다. 짧은 가지를 뺀다.
    Length,
    // 밑동 굵기다. 가는 가지를 뺀다.
    Radius,
    // 받은 빛이다. 그늘진 가지를 뺀다. 성장 자료가 있어야 한다.
    Light,
    // 나이다. 어린 가지를 뺀다. 성장 자료가 있어야 한다.
    Age,
    // 세대다. 깊이 갈라진 가지를 뺀다.
    Generation
};

} // namespace rocks::plant
