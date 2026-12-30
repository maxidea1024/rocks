#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Terrain/Splines/TerrainSplinePointValues.h>
#include <Terrain/Splines/TerrainSplineSegmentValues.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 한 지형의 spline 점과 segment 모두의 값 사본이다(Docs/Design/Terrain 8.12.2절). 곡선 계산과
// 래스터는 이 값만 읽으므로 World 없이 시험하고 다른 스레드에서도 쓸 수 있다. 번호는
// TerrainSplinesComponent의 points, segments와 같다. 이동 전용이고 복사는 TryCopyFrom이다.
//
// 사용 예:
//   TerrainSplineNetwork network;
//   component.CopyNetwork(network);
//   TerrainSplineShape shape;
//   shape.Build(network);
struct ROCKS_TERRAIN_API TerrainSplineNetwork {
    TerrainSplineNetwork() noexcept : points(TerrainAllocator()), segments(TerrainAllocator()) {
    }

    Array<TerrainSplinePointValues> points;
    Array<TerrainSplineSegmentValues> segments;

    // point에 이어진 segment의 끝 수다. 자기에게 이어진 segment는 둘로 센다.
    uint32 ConnectionCount(uint32 point) const noexcept;

    // 값이 모두 같은지다. 유한하지 않은 값이 있으면 자기 자신과도 다르다.
    bool IsSame(const TerrainSplineNetwork& other) const noexcept;

    // other를 복사한다. 오류: 할당 실패(바뀌지 않는다).
    Result<void> TryCopyFrom(const TerrainSplineNetwork& other) noexcept;
};

} // namespace rocks
