#pragma once

#include <Base/Types.h>

namespace rocks::plant {

// 색의 양 끝이 되는 값이다. least가 most보다 크지 않다.
struct PlantValueRange {
    float least = 0.0f;
    float most = 0.0f;

    // value가 범위에서 차지하는 자리다. 0에서 1까지로 자르고, 범위의 폭이 없으면 0이다.
    float ShareOf(float value) const noexcept {
        const float width = most - least;
        const float share = width > 0.0f ? (value - least) / width : 0.0f;
        return share > 0.0f ? (share < 1.0f ? share : 1.0f) : 0.0f;
    }

    bool operator==(const PlantValueRange& other) const noexcept = default;
};

} // namespace rocks::plant
