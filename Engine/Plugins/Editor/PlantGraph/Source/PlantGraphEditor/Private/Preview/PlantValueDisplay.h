#pragma once

#include "PlantPreviewDirection.h"
#include "PlantValueRange.h"

#include <Core/Optional.h>

namespace rocks::plant {

// 점의 값을 미리보기에 어떻게 그릴지다(Docs/Design/Foliage 21.8절). 무엇의 값인지는
// PlantPreviewValue가 정한다.
struct PlantValueDisplay {
    // 글자, 구, 화살표를 그리는 점의 상한이다.
    static constexpr usize MaxPoints = 500;

    bool hasText = false;
    bool hasSpheres = false;
    PlantPreviewDirection direction = PlantPreviewDirection::None;
    // 사람이 정한 색의 범위다. 없으면 결과의 가장 작은 값과 가장 큰 값이다.
    Optional<PlantValueRange> range{};
};

} // namespace rocks::plant
