#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <TerrainTools/World/TerrainMergeOutcome.h>
#include <TerrainTools/World/TerrainWorldMergeOptions.h>

namespace rocks {

class TerrainCollisionSource;
class TerrainPaintLayerSource;
class World;

// World에 놓인 지형의 병합 예약을 처리한다(Docs/Design/Terrain 2.7절 TN2d1 세부 — UE
// UpdateLayersContent, 5.3절 6의 앞부분). 누가 언제 부르는지(처리 시점)는 TN2d4다.
//
// 사용 예(에디터 처리 시점):
//   auto processed = TerrainWorldMerge::Process(world, terrainGuid, paintLayers, collision,
//                                               world.Access());
//   if (!processed) { /* 남은 예약은 되돌려졌다 — 다음 처리 시점이 다시 한다 */ }
struct ROCKS_TERRAINTOOLS_API TerrainWorldMerge {
    // 지형(terrainGuid)의 예약(TerrainWorldSubsystem::TakeMergeRequests)을 꺼내 처리한다. 예약이
    // 없으면 아무것도 하지 않는다(결과 모두 0, 편집 묶음을 열지 않는다). full 예약은 모든
    // component에, component 예약은 그 component에 OR로 합친다.
    //
    // - 높이(Heightmap 예약): edit layer 순서로 MergeHeights해 merged.heights에 넣는다.
    // - 법선: 높이를 바꾼 component마다 정점 사각형을 한 줄 넓힌 곳의 법선을 모든 높이를 넣은 뒤
    //   다시 구해(scale은 Frame) 그 정점을 가진 component 모두에 쓴다. 자기 지형에 없는 정점은
    //   맞닿은 같은 LOD 그룹 지형의 병합 높이를 쓰고, 그 줄을 neighborEdges에 적는다(9.3.1절).
    // - bounds·LOD 오차: 높이를 바꾼 component의 cachedLocalBox·mipToMipMaxDeltas를 다시 구해
    //   EditObjects(origin Tool, access)로 쓴다(같은 값은 쓰지 않는다).
    // - weight(Weightmap 예약): 칠 layer 목록(info 칠 layer 테이블 순서, 테이블에 없는 것은
    //   AssetId 순)의 섞기 값을 paintLayers에 묻고 MergeWeights한 뒤, 모두 0인 칠 layer를 빼고
    //   merged.weights에 넣는다. 구멍 layer는 늘 Additive·alpha 1이고, subtractiveLayers의 칠
    //   layer는 Subtractive다.
    // - 배치 필드: 0 아닌 칠 layer와 이름의 집합이 weightmapLayerAllocations와 다르면 그
    // component의
    //   proxy 묶음 전체로 TerrainWeightmapLayout을 다시 만들어 값이 바뀐 component에
    //   EditObjects(origin Tool)로 쓴다(열린 Transaction이 있으면 그 Transaction이 기록한다).
    // - 충돌(4.6절 5 TN3c1 세부): Collision 예약을 받았거나 높이·weight를 병합했거나 배치를 쓴
    //   component마다 TerrainCollisionBuild::Build로 충돌 데이터를 만들어(소스 collision) 짝
    //   TerrainCollisionComponent의 데이터와 다르면 SetCollisionData로 넣는다. 입력은 merged로
    //   만든 heightmap 사슬, 배치 순서의 merged weight 평면, proxy의 mip·기본 물리 재질,
    //   component cachedLocalBox다. 짝이 없으면 Warning을 남기고 건너뛴다. 실패·미룸이 있거나
    //   예약한 높이·weight를 병합하지 못한 component는 만들지 않고 Collision 예약을 되돌린다.
    // - 그룹 이웃: 새 높이와 다른 줄을 저장한 이웃 지형의 component에 Heightmap을 예약한다
    //   (outcome.groupNeighbors, 그 지형들은 options.groupTerrains). 부르는 쪽이 이어서 처리한다.
    // - 알림: 바꾼 component마다 NotifyMergedDataChanged(바꾼 종류 — 충돌은 알리지 않는다)를
    //   부른다.
    // - 미룸(options.deferFieldWrites — 5.7절 TN2d4c2): bounds·배치 필드를 쓰지 않는다. 경계 값이
    //   지금 필드와 다른 component는 Heightmap 예약을, 0 아닌 칠 layer 집합이 배치와 다른
    //   component는 merged weight를 그대로 두고 Weightmap 예약을 되돌린다(Error 없음 —
    //   outcome.deferredComponents). 높이·법선·집합이 같은 weight는 넣고 알린다.
    //
    // - 읽지 못한 텍스처(15.7절): 텍스처를 읽지 못한 패치에 닿는 component는 병합하지 않고 예약을
    //   되돌린다(Error 없음 — outcome.blockedComponents).
    //
    // 실패: 지형 색인이 없거나 지형이 없으면 NotFound, 묶음 열기(TerrainWorldEdit::Open)의
    // 오류는 그대로다. component마다 독립이라 한 component의 실패(섞기 값 없음·병합 입력 오류·
    // 필드 쓰기 실패·충돌 만들기 실패·배치에 있는 칠 layer의 merged 평면 없음 InvalidArgument·
    // 할당)는 Error 로그를 남기고 나머지를 이어 처리한 뒤 첫 오류를 돌려준다.
    // 처리하지 못한 예약은 RequestMerge·RequestFullMerge로 되돌린다(다음 처리 시점이 다시
    // 한다 — 되돌리기도 실패하면 Error 로그). 이미 바꾼 component는 그대로이고 알림도 했다.
    //
    // 스레드: World 게임 스레드 전용이다. access는 EditObjects에 넘기는 부르는 쪽 문맥이다.
    // paintLayers·collision은 이 호출 동안만 빌린다.
    static Result<TerrainMergeOutcome>
    Process(World& world, const Guid& terrainGuid, TerrainPaintLayerSource& paintLayers,
            TerrainCollisionSource& collision, const ObjectAccessContext& access,
            const TerrainWorldMergeOptions& options = {}) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
