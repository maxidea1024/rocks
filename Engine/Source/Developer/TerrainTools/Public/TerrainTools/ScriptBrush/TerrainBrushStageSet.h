#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Terrain/Edit/TerrainBrushStageData.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStage.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageUse.h>
#include <TerrainTools/World/TerrainWorldEditLayer.h>

namespace rocks {

class TerrainInfo;
class World;

// 지형 하나의 스크립트 brush를 World에서 읽어 굳힌 단의 목록이다(Docs/Design/Terrain 18.5절).
// 병합과 합성 읽기가 만들어, 저장된 결과(TerrainMergedData::brushStages)를 어디에 넣을지 정한다.
// 만든 뒤에는 World를 보지 않는다.
//
// 사용 예:
//   auto stages = TerrainBrushStageSet::Collect(world, *info, layers);
//   if (!stages) { return stages.Error(); }
//   const TerrainMergeKind kinds =
//       stages.Value().CompareRows(data.merged.brushStages.View());
//   if (kinds != TerrainMergeKind::None) {
//       (void)subsystem->RequestMerge(guid, component, kinds);
//   }
class ROCKS_TERRAINTOOLS_API TerrainBrushStageSet {
public:
    TerrainBrushStageSet() noexcept = default;
    TerrainBrushStageSet(TerrainBrushStageSet&&) noexcept = default;
    TerrainBrushStageSet& operator=(TerrainBrushStageSet&&) noexcept = default;
    TerrainBrushStageSet(const TerrainBrushStageSet&) = delete;
    TerrainBrushStageSet& operator=(const TerrainBrushStageSet&) = delete;

    // layers(아래부터)에서 유효한 brush가 있는 것을 모은다: layer가 보이고 brush를 받으며, brush가
    // 보이고 지형과 같은 레벨에 있고 바꾸는 것이 있다. 지형에 없는 칠 layer의 이름은
    // 건너뛴다(알리는 것은 에디터의 일이다). 게임 스레드에서 부른다. 오류: brush를 읽지 못한 오류,
    // 할당 실패.
    static Result<TerrainBrushStageSet> Collect(World& world, const TerrainInfo& info,
                                                Span<const TerrainWorldEditLayer> layers) noexcept;

    // 아래 layer부터다.
    Span<const TerrainBrushStage> Stages() const noexcept {
        return stages_.View();
    }

    // layer의 단이다. 없으면 null이다.
    const TerrainBrushStage* Find(const Guid& layer) const noexcept;

    // component에 저장된 행 rows가 지금의 단과 맞지 않아 다시 병합할 종류다: 단이 없어진 행이
    // 남았거나, 단이 생겼는데 낡았다는 표시가 없다. brush의 값이 바뀐 것은 여기서 알 수
    // 없다(18.7절의 상태 해시가 안다).
    TerrainMergeKind CompareRows(Span<const TerrainBrushStageData> rows) const noexcept;

    // component의 행 rows가 모든 단의 맞는 결과를 가졌는지다. 아직 결과가 없거나 낡은 단이 있으면
    // 거짓이다. rows는 병합이 끝난 것이어야 한다.
    bool AreRowsCurrent(Span<const TerrainBrushStageData> rows) const noexcept;

    // kind(Heightmap이나 Weightmap 하나)를 병합한 뒤 rows를 고친다: 단이 없어진 행의 그 종류를
    // 지우고, uses의 낡음을 적고, 단의 행이 없으면 만든다. uses는 이 병합이 쓴 단 모두다. 실패는
    // 할당 오류이고 rows는 그대로다.
    Result<void> UpdateRows(TerrainMergeKind kind, Span<const TerrainBrushStageUse> uses,
                            Array<TerrainBrushStageData>& rows) const noexcept;

private:
    // layer의 단이 kind를 바꾸는지다.
    bool Changes(const Guid& layer, TerrainMergeKind kind) const noexcept;

    Array<TerrainBrushStage> stages_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
