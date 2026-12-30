// 전역 거리장의 객체 격자에 객체 하나를 끼우는 식이다(Docs/Design/Renderer 37.5j절 3). 메시
// (GlobalDistanceFieldPageObjects.rsf)와 지형(GlobalDistanceFieldTerrainObjects.rsf)이 같은 순서로 놓게 한다.
//
// 사용 예:
//   const float farthest = GlobalFieldObjectCellFarthest(cellExtent);
//   if (abs(surface) < farthest) {
//       nearest = InsertGlobalFieldObject(nearest, PackGlobalFieldObject(surface, cellExtent, sceneRow));
//   }
//
// include하기 전에 GlobalDistanceFieldUpdate.rsh가 있어야 한다.
#pragma once

// 칸의 밖으로 이만큼(cm) 떨어진 표면까지 적는다.
float GlobalFieldObjectRange() {
    return 0.5 * GlobalFieldVoxelLength() * float(GlobalDistanceFieldObjectRangeHalfVoxels);
}

// 칸의 중심에서 적는 표면까지의 가장 먼 거리다. cellExtent는 칸의 반 크기다.
float GlobalFieldObjectCellFarthest(float cellExtent) {
    return sqrt(3.0) * cellExtent + GlobalFieldObjectRange();
}

// 중심에서 표면까지의 거리(안쪽은 음수)와 GPU Scene 행을 word 하나에 담는다. 가까운 것이 작다.
uint PackGlobalFieldObject(float surface, float cellExtent, uint sceneRow) {
    const float farthest = GlobalFieldObjectCellFarthest(cellExtent);
    const float closest = -0.25 * cellExtent;
    const uint quantized = uint(saturate((surface - closest) / (farthest - closest)) * 255.0 + 0.5);
    return (quantized << GlobalDistanceFieldObjectDistanceShift) | (sceneRow & GlobalDistanceFieldObjectRowMask);
}

// 작은 것부터 놓인 넷에 값을 끼우고 가장 큰 것을 버린다.
uint4 InsertGlobalFieldObject(uint4 sorted, uint value) {
    const uint4 smaller = min(sorted, value.xxxx);
    const uint4 larger = max(sorted, value.xxxx);
    return uint4(smaller.x, min(larger.x, sorted.y), min(larger.y, sorted.z), min(larger.z, sorted.w));
}
