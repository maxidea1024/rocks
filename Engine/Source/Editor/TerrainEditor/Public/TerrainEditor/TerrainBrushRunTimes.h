#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks {

// 스크립트 brush의 단 하나를 돌려 넣는 데 든 시간이다(TerrainEditorBrushes::LastRun —
// Docs/Design/Terrain 18.6절). 시간은 나노초다. 결과가 예약한 병합의 시간은 들지 않는다.
struct TerrainBrushRunTimes {
    Guid terrainGuid;
    Guid layer;
    // render target의 크기와, 그린 대상(높이나 칠 layer)의 수다. 아직 돌지 않았으면 대상이 0이다.
    int32 sizeX = 0;
    int32 sizeY = 0;
    uint32 targets = 0;
    // 아래 layer를 합쳐 단의 입력을 준비했다.
    uint64 prepare = 0;
    // 입력을 render target의 픽셀로 바꿨다.
    uint64 input = 0;
    // render target을 만들고 brush를 불러 요청을 줄에 넣었다.
    uint64 record = 0;
    // 묶음을 보낸 때부터 끝났다는 알림까지다. 올리기, 복사, 그리기, 읽기와 그 앞의 셰이더 컴파일이
    // 함께 든다.
    uint64 draw = 0;
    // 읽은 픽셀을 component의 결과로 바꿔 적었다.
    uint64 store = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
