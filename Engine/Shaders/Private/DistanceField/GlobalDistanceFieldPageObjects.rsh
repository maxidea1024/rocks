// 전역 거리장의 위치 가까이에 표면이 있는 객체를 읽는다(Docs/Design/Renderer 37.5j절 3, UE
// GlobalDistanceFieldObjectGrid.ush). 만드는 쪽은 GlobalDistanceFieldPageObjects.rsf다. Radia를 쓰는 view에만 있다.
//
// include하기 전에 GlobalDistanceFieldCommon.rsh의 자원 다섯과
// ByteAddressBuffer globalDistanceFieldPageObjects를 선언해야 한다.
//
// 사용 예:
//   const uint4 cell = LoadGlobalDistanceFieldObjects(position, clipmap);
//   if (cell.x != GlobalDistanceFieldNoObject) {
//       const uint row = cell.x & GlobalDistanceFieldObjectRowMask;     // GPU Scene 행
//   }
#pragma once

#include "/Engine/Private/DistanceField/GlobalDistanceFieldCommon.rsh"

// 위치가 든 칸의 객체 넷이다(가까운 순서, 빈 자리는 GlobalDistanceFieldNoObject). page가 없으면 모두 비었다.
uint4 LoadGlobalDistanceFieldObjects(float3 position, uint clipmap) {
    const GlobalDistanceFieldPage page =
        LocateGlobalDistanceFieldPage(LoadGlobalDistanceFieldClipmap(clipmap), clipmap, position);
    uint4 nearest = GlobalDistanceFieldNoObject.xxxx;
    if (page.valid) {
        const float scale =
            float(GlobalDistanceFieldObjectCellsPerAxis) / float(GlobalDistanceFieldUniquePageSize);
        const uint3 cell = min(uint3(page.voxel * scale), GlobalDistanceFieldObjectCellsPerAxis - 1u);
        const uint index =
            (cell.z * GlobalDistanceFieldObjectCellsPerAxis + cell.y) * GlobalDistanceFieldObjectCellsPerAxis + cell.x;
        const uint number = page.number * GlobalDistanceFieldObjectCells + index;
        nearest = globalDistanceFieldPageObjects.Load4(number * GlobalDistanceFieldObjectCellBytes);
    }

    return nearest;
}
