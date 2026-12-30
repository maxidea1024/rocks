#pragma once

#include <Base/Types.h>

namespace rocks {

// spline이 칠 layer 하나를 제대로 칠하지 못한 까닭이다(TerrainSplineLayerIssue).
enum class TerrainSplineLayerIssueKind : uint8 {
    // segment의 layerName이 지형의 칠 layer 목록에 없다. 칠하지 않았다.
    UnknownLayer,
    // 목록에는 있지만 layer info가 없다. 칠하지 않았다.
    NoLayerInfo,
    // 변조의 tiling이 0에 가깝다. 변조 없이 칠했다.
    BadTiling,
    // 변조를 읽지 못했다. 그 칠 layer의 weight를 옛것으로 두었다.
    UnreadableModulation,
};

} // namespace rocks
