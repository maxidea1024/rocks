#pragma once

namespace rocks {

// 지형의 높이맵이 담을 수 있는 World Z(cm)의 범위다.
struct TerrainHeightRange {
    double least = 0.0;
    // 높이맵 가운데 값의 World Z다.
    double middle = 0.0;
    double most = 0.0;
};

} // namespace rocks
