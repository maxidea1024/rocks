#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 식물 그래프가 밖으로 낸 값의 형식이다(Docs/Design/Foliage 21.9절).
ROCKS_ENUM()
enum class PlantParameterType : uint8 {
    // 실수.
    Number,
    // 정수.
    Integer,
    // 켜고 끄기.
    Toggle,
    // StaticMesh.
    Mesh,
    // 머티리얼이나 머티리얼 인스턴스.
    Material
};

} // namespace rocks::plant
