#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageSet.h>
#include <TerrainTools/ScriptBrush/TerrainBrushStageState.h>

namespace rocks {

class TerrainBrushCodeSource;
class TerrainInfo;
class World;

// 지형 하나의 단과 그 상태 해시다(Docs/Design/Terrain 18.7절). 에디터가 프레임마다 읽어 저장된
// 결과와 견준다.
//
// 사용 예:
//   auto states = TerrainBrushStates::Read(world, *info, nullptr);
//   if (states && states.Value().Key() != seen) {
//       Array<TerrainMergeKind> stale(TerrainAllocator());
//       auto requested = states.Value().CheckRows(world, guid, stale);
//   }
class ROCKS_TERRAINTOOLS_API TerrainBrushStates {
public:
    TerrainBrushStates() noexcept = default;
    TerrainBrushStates(TerrainBrushStates&&) noexcept = default;
    TerrainBrushStates& operator=(TerrainBrushStates&&) noexcept = default;
    TerrainBrushStates(const TerrainBrushStates&) = delete;
    TerrainBrushStates& operator=(const TerrainBrushStates&) = delete;

    // 지금의 단과 상태를 읽는다. World를 바꾸지 않는다. 오류: edit layer를 읽지 못한 오류(원인
    // Error 로그), TerrainBrushStageSet::Collect와 ReadTerrainBrushStageState의 오류.
    static Result<TerrainBrushStates> Read(World& world, const TerrainInfo& info,
                                           const TerrainBrushCodeSource* code) noexcept;

    // 아래 layer부터다.
    Span<const TerrainBrushStage> Stages() const noexcept {
        return stages_.Stages();
    }

    // Stages와 같은 순서다.
    Span<const TerrainBrushStageState> States() const noexcept {
        return states_.View();
    }

    // layer의 단의 번호다. 없으면 Stages의 수다.
    usize IndexOf(const Guid& layer) const noexcept;

    // 단들과 상태를 하나로 낸 값이다. 같으면 저장된 결과를 다시 견줄 까닭이 없다.
    const ContentHash& Key() const noexcept {
        return key_;
    }

    // 지형의 모든 component의 저장된 결과를 견준다. 상태가 다른 종류의 낡음(staleStates)을 적거나
    // 풀고, 그 component의 proxy를 저장할 것으로 둔다. 단이 생기거나 없어져 맞지 않는 component는
    // 병합을 예약한다. stale은 Stages와 같은 순서로, 단마다 다시 그려야 하는 종류다. 병합을 새로
    // 예약했으면 참이다(이미 남은 예약은 세지 않는다). 편집 기록에 남지 않는다.
    //
    // 오류: 지형이 색인에 없으면 NotFound, component를 읽거나 예약하지 못한 오류, 할당 실패.
    // 실패해도 그때까지 적은 낡음은 남는다.
    Result<bool> CheckRows(World& world, const Guid& terrainGuid,
                           Array<TerrainMergeKind>& stale) const noexcept;

private:
    TerrainBrushStageSet stages_;
    Array<TerrainBrushStageState> states_{TerrainAllocator()};
    ContentHash key_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
