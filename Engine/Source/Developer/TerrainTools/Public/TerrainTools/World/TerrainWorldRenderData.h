#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <TerrainTools/World/TerrainRenderDataOutcome.h>

namespace rocks {

class World;

// 병합 결과에서 World 지형의 렌더 자료(공유 heightmap·로컬 상자·LOD 오차·weightmap)를 만들어
// component에 넣는다(Docs/Design/Terrain 3.10.3절 TN4c·14.7.2절 TN5e2 — UE UpdateLayersContent의
// 텍스처 갱신 뒤 render 갱신 몫). 병합 바로 뒤에 에디터 병합 처리기(TerrainEditorMerge)가 부른다.
//
// 사용 예:
//   if (subsystem->HasRenderRequests(guid)) {
//       auto built = TerrainWorldRenderData::Process(world, guid);
//       // 실패한 proxy·component는 Error를 남기고 예약이 되돌려졌다
//   }
struct ROCKS_TERRAINTOOLS_API TerrainWorldRenderData {
    // 지형(terrainGuid)의 렌더 예약(TerrainWorldSubsystem::TakeRenderRequests)을 꺼내 처리한다.
    // 예약이 없으면 아무것도 하지 않는다(결과 모두 0).
    //
    // - component 예약: 그 영역의 mip 사슬을 병합 높이·법선에서 만들어
    //   TerrainComponent::UpdateHeightmap으로 넣는다. 자리가 없는 component는 그 proxy의 전체
    //   예약으로 바꾼다.
    // - weight 예약: 배치가 그대로면 그 component가 쓰는 텍스처의 채널만 고쳐 올리고, 바뀌었으면 그
    //   proxy의 weightmap을 다시 만들어 TerrainProxy::SetWeightmaps로 한 번에 바꾼다. 바뀌지 않은
    //   component끼리만 쓰는 텍스처는 그대로 둔다. 배치가 손상된 component는 Error를 남기고 칠
    //   layer 없이 그린다.
    // - proxy 예약: component를 공유 텍스처에 놓고(TerrainHeightmapSharing) 텍스처를 모두 새로
    //   만들고 weightmap도 만들어 TerrainProxy::SetRenderData로 한 번에 바꾼다.
    // - 편집 소스나 병합 결과가 없는 component는 건너뛴다(Warning, 다시 예약하지 않는다). proxy
    //   예약이면 그 component의 자리를 비운다.
    //
    // 필드를 쓰지 않는다(편집·Transaction과 상관없다). 이 World의 객체를 빌리지 않은 게임
    // 스레드에서 부른다.
    //
    // 오류: 지형 색인이나 지형이 없음 NotFound, 예약 꺼내기의 할당 실패(예약 그대로), 처리한 것 중
    // 첫 오류(그 proxy·component의 예약은 되돌리고 나머지는 처리한다 — 항목마다 Error 로그).
    static Result<TerrainRenderDataOutcome> Process(World& world, const Guid& terrainGuid) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
