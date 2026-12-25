#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>
#include <Plume/PlumeRibbonUvParams.h>

namespace rocks {

// 리본 하나의 정보다(UE FRibbonMultiRibbonInfo — Docs/Design/Plume/10-Renderers/
// 10.15-Pu7bRibbonVertexData.ko.md 10.15.5절). 구간이 없는 리본은 모든 칸이 0이다(UE AddZeroed).
// - startPosition·endPosition: 머리·꼬리 입자의 시뮬레이션 공간 위치(월드 변환은 PU7e — PUD225).
// - firstSegment·segmentCount: PlumeRibbonVertexData::segments 안 구간.
// - firstSorted·lastSorted: 첫·마지막 순 번호(sortedIndices 번호).
// - uv0·uv1: 채널마다 U 배율·offset·분포 배율.
//
// 사용 예:
//   for (uint32 s = info.firstSegment; s < info.firstSegment + info.segmentCount; ++s) { ... }
//
// 수명: 값 타입이다.
struct PlumeRibbonInfo {
    Vec3d startPosition = Vec3d::Zero();
    Vec3d endPosition = Vec3d::Zero();
    uint32 firstSegment = 0;
    uint32 segmentCount = 0;
    uint32 firstSorted = 0;
    uint32 lastSorted = 0;
    PlumeRibbonUvParams uv0;
    PlumeRibbonUvParams uv1;
};

} // namespace rocks
