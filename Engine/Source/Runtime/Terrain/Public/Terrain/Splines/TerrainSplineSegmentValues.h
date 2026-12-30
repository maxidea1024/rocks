#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Name.h>
#include <Terrain/Splines/TerrainSplineSegmentMeshes.h>
#include <Terrain/Splines/TerrainSplineShared.h>
#include <Terrain/Splines/TerrainSplineSocket.h>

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
    // 두 끝이 붙는 점 메시의 socket이다. 점에 메시가 없으면 뜻이 없다.
    TerrainSplineSocket startSocket;
    TerrainSplineSocket endSocket;
    // 칠할 layer 이름이다. 비면 칠하지 않는다.
    Name layerName;
    bool raisesTerrain = true;
    bool lowersTerrain = true;
    // meshes가 여럿일 때 자리마다 하나를 고르는 난수의 시작이다. 0이면 아직 정하지 않았고,
    // TerrainSplineEdit::Apply가 새 객체의 이름에서 정한다.
    int32 randomSeed = 0;
    // segment를 따라 놓을 메시들과 그 설정이다(8.13.2절).
    TerrainSplineShared<TerrainSplineSegmentMeshes> meshes;

    // 모양을 정하는 모든 값이 유한한지다.
    bool IsFinite() const noexcept {
        return math::IsFinite(startTangentLength) && math::IsFinite(endTangentLength) &&
               startSocket.IsFinite() && endSocket.IsFinite();
    }

    friend bool operator==(const TerrainSplineSegmentValues&,
                           const TerrainSplineSegmentValues&) noexcept = default;
};

} // namespace rocks
