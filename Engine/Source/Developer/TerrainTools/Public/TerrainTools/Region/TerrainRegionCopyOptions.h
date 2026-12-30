#pragma once

namespace rocks {

// 지형의 한 부분을 복사하는 방법이다(CopyTerrainRegion).
struct TerrainRegionCopyOptions {
    // 선택 영역이 있으면 그 mask만큼만 복사한다(UE bUseSelectedRegion). mask를 뒤집는 설정은 보지
    // 않는다(UE).
    bool usesRegion = true;
    // 높이와 함께 지형의 모든 칠 layer와 구멍을 복사한다(UE bApplyToAllTargets). 거짓이면
    // 높이만이다.
    bool copiesAllLayers = true;
};

} // namespace rocks
