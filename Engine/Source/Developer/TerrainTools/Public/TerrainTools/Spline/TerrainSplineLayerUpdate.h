#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/Spline/TerrainSplineUpdateOutcome.h>

namespace rocks {

class TerrainSplineModulationSource;
class World;

// 지형의 spline 모양대로 spline edit layer의 데이터를 다시 만든다(Docs/Design/Terrain 8.12.3절 — UE
// ALandscape::UpdateAllLandscapeSplines와 ULandscapeInfo::ApplySplines). 그 layer는 사람이 고치지
// 않는다: 늘 spline에서 구한 값이다. 누가 언제 부르는지는 병합 처리기(TerrainEditorMerge)가 정한다.
//
// 사용 예:
//   TerrainSplineUpdateOutcome outcome;
//   if (auto updated = TerrainSplineLayerUpdate::Process(world, terrainGuid, modulation, outcome);
//       !updated) { /* 아무것도 바뀌지 않았다 */ }
struct ROCKS_TERRAINTOOLS_API TerrainSplineLayerUpdate {
    // 지형 주인 terrain의 spline edit layer(TerrainSplineLayer)의 guid다. 없으면 비움이다. 오류:
    // 주인이나 layer 객체를 빌리지 못함.
    static Result<Optional<Guid>> FindLayer(World& world, ObjectHandle terrain) noexcept;

    // 다시 만들고, 달라진 component만 바꾼 뒤 그 병합과 재저장(TerrainInfo::ModifiedProxies)을
    // 예약한다. spline layer가 없으면 할 일이 없다. spline이 없으면 layer를 비운다. 잠기거나 숨은
    // spline layer도 갱신한다. 바꾼 것은 undo에 기록하지 않는다(spline을 되돌리면 다시 만든다).
    //
    // 모두 계산한 뒤에 바꾼다. 오류면 아무것도 바꾸지 않았고, 일부 병합이 이미 예약됐을 수 있다:
    // 지형이 없음 NotFound, 묶음 열기(TerrainWorldEdit::Open)의 오류, 역변환이 없는 지형 변환
    // InvalidArgument, 할당 실패. 칠 layer의 문제는 오류가 아니라 outcome.issues다.
    //
    // 스레드: World의 게임 스레드 전용이다.
    static Result<void> Process(World& world, const Guid& terrainGuid,
                                TerrainSplineModulationSource& modulation,
                                TerrainSplineUpdateOutcome& outcome) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
