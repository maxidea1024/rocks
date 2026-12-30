#pragma once

#include <Base/Types.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스트리밍 소스가 셀을 고르는 범위 하나다(UE FStreamingSourceShape — Docs/Design/WorldStreaming
// 2.6.1절). 구이거나 부채꼴이고, 자리와 방향은 소스 기준이다. 거리는 cm, 각은 도다.
//
// 사용 예(앞쪽 90도만, 격자 범위의 두 배까지):
//   StreamingSourceShape ahead;
//   ahead.loadingRangeScale = 2.0f;
//   ahead.isSector = true;
//   ahead.sectorAngle = 90.0f;
ROCKS_STRUCT()
struct StreamingSourceShape {
    ROCKS_GENERATED_BODY()

    static constexpr float DefaultRadius = 10000.0f;
    static constexpr float FullAngle = 360.0f;

    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Uses the loading range of each grid as the radius.")
    bool useGridLoadingRange = true;
    // useGridLoadingRange가 참일 때 격자 로드 범위에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Min = 0,
                   Help = "Multiplies the loading range of the grid.")
    float loadingRangeScale = 1.0f;
    // useGridLoadingRange가 거짓일 때의 반지름이다.
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Centimeters", Min = 0,
                   Help = "Radius when the loading range of the grid is not used.")
    float radius = DefaultRadius;
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Covers a sector of the sphere instead of the whole sphere.")
    bool isSector = false;
    // 부채꼴이 벌어진 각이다(방향의 양쪽으로 절반씩).
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Degrees", Min = 0, Max = 360,
                   Help = "Opening angle of the sector.")
    float sectorAngle = FullAngle;
    ROCKS_PROPERTY(Edit, Category = "World Streaming", Units = "Centimeters",
                   Help = "Offset from the streaming source.")
    Vec3d location{};
    ROCKS_PROPERTY(Edit, Category = "World Streaming",
                   Help = "Direction of the sector relative to the streaming source.")
    Rotator<double> rotation{};
};

} // namespace rocks
