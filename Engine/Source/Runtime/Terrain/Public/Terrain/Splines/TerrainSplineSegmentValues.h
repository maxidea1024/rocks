#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 지형 spline segment 하나의 값이다(Docs/Design/Terrain 8.12.2절 — UE ULandscapeSplineSegment).
// 점은 TerrainSplineNetwork::points의 번호로 가리킨다.
struct TerrainSplineSegmentValues {
    // 가리키는 점이 없음을 뜻한다(손상된 자료). 그런 segment는 그리지도 래스터하지도 않는다.
    static constexpr uint32 NoPoint = NumericLimits<uint32>::Max();

    uint32 startPoint = NoPoint;
    uint32 endPoint = NoPoint;
    // 접선 길이다. 음수면 점의 뒤쪽으로 나간다.
    float startTangentLength = 0.0f;
    float endTangentLength = 0.0f;
    // 칠할 layer 이름이다. 비면 칠하지 않는다.
    Name layerName;
    bool raisesTerrain = true;
    bool lowersTerrain = true;

    friend bool operator==(const TerrainSplineSegmentValues&,
                           const TerrainSplineSegmentValues&) noexcept = default;
};

} // namespace rocks
