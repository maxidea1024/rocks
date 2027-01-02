#pragma once

#include <Core/Math/Quaternion.h>

namespace rocks::plant {

// 자리 하나에 붙일 나무다(Docs/Design/Foliage 17.18절).
struct PlantGraft {
    // PlantGraftStock::Plants의 색인이다.
    uint32 plant = 0;
    Quat rotation = Quat::Identity();
    float scale = 1.0f;
    // 자리의 가지, 그 가지에서 바로 앞 점의 차례, 다음 점까지의 비율이다.
    uint32 branch = 0;
    uint32 segment = 0;
    float fraction = 0.0f;
    // 아래는 AttachPlantGrafts가 채운다. 붙는 점의 색인과, 그 점이 가지의 마지막 점인지다.
    uint32 point = 0;
    bool isAtEnd = false;
};

} // namespace rocks::plant
