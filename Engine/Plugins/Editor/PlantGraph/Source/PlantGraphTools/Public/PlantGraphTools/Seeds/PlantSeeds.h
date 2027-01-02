#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks::plant {

// 식물 하나가 자랄 자리다(Docs/Design/Foliage 15.4절). 단위는 cm다.
struct PlantSeedPoint {
    Vec3 position;
    // 줄기가 시작하는 굵기다.
    float radius = 0.0f;
};

// 씨앗 점들이다. 식물 그래프의 `Seeds` 핀이 나른다.
struct PlantSeeds {
    explicit PlantSeeds(Allocator& allocator) noexcept : points(allocator) {
    }

    Array<PlantSeedPoint> points;
};

} // namespace rocks::plant
