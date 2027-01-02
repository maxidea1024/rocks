#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 줄기의 정점 하나가 따르는 본들이다(Docs/Design/Foliage 18.3절). 차례는 제 본, 앞 본, 다음 본이다.
struct PlantBoneWeights {
    static constexpr usize Count = 3;
    static constexpr uint32 Total = 65535;

    // 가중치가 0인 것은 쓰지 않는 칸이고 본은 0이다.
    uint16 bones[Count] = {};
    // 합이 Total이다.
    uint16 weights[Count] = {};

    bool operator==(const PlantBoneWeights& other) const noexcept = default;
};

} // namespace rocks::plant
