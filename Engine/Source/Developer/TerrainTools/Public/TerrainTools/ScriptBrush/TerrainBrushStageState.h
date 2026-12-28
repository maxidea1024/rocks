#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

class TerrainBrushCodeSource;
class TerrainInfo;
class World;
struct TerrainBrushStage;

// 단 하나의 상태 해시다(Docs/Design/Terrain 18.7절). 저장된 결과(TerrainBrushStageData)를 만든
// 때의 값과 견주어, brush나 지형의 자리가 바뀌어 다시 그려야 하는지를 정한다. 입력이 바뀐 것은 들지
// 않는다.
struct TerrainBrushStageState {
    // 단이 바꾸지 않는 종류는 0이다.
    ContentHash heights;
    ContentHash weights;

    const ContentHash& Of(TerrainMergeKind kind) const noexcept {
        return kind == TerrainMergeKind::Heightmap ? heights : weights;
    }

    bool operator==(const TerrainBrushStageState&) const noexcept = default;
};

// stage의 brush들과 지형의 지금 상태로 해시를 낸다. World를 바꾸지 않는다. code가 null이면
// 스크립트의 코드를 넣지 않는다. 게임 스레드에서, brush나 지형을 빌리지 않은 채 부른다.
//
// 오류: 지형의 자리를 모르거나 component가 없으면 NotFound, brush와 그 객체를 읽지 못한 오류,
// code의 오류, 할당 실패.
//
// 사용 예:
//   auto state = ReadTerrainBrushStageState(world, *info, stage, nullptr);
//   if (state && state.Value().heights != row.heightState) { /* 다시 그린다 */ }
ROCKS_TERRAINTOOLS_API Result<TerrainBrushStageState>
ReadTerrainBrushStageState(World& world, const TerrainInfo& info, const TerrainBrushStage& stage,
                           const TerrainBrushCodeSource* code) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
