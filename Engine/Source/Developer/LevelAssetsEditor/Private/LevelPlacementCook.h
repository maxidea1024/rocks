#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Object/InstancedStruct.h>

// 레벨 쿠킹의 배치 기록 고치기다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B2). 쿠킹하는
// 레벨과, 그 셀에 굽는 안쪽 레벨(Docs/Design/WorldStreaming 3.8절)이 함께 쓴다.
namespace rocks::level_detail {

// 배치 쿠킹 dispatch의 사용자 값이다.
struct LevelPlacementCookRun {
    // 배치가 든 레벨의 쿠킹 문맥이다(굽는 안쪽 레벨이면 그 레벨의 색인 항목·bulk).
    CookContext* context = nullptr;
    Span<const LevelPlacementCookerRow> cookers;
    // 스트리밍 레벨이면 저장 뒤 바뀐 배치를 센다(Docs/Design/WorldStreaming 3.1절).
    bool countStale = false;
    uint32 stale = 0;
    // 그 가운데 본문 순서로 첫 배치다.
    LevelStalePlacement firstStale;
};

// 원소마다 그 타입의 쿠커를 부른다(LevelRecodePlacements::cook — user = LevelPlacementCookRun*).
// 쿠커가 없는 타입은 그대로 두고 타입마다 Warning 한 줄이다(16.37.3절 B1). 오류: 쿠커 오류(진단은
// 쿠커가 둔다), 할당 실패.
Result<void> CookLevelPlacements(Array<InstancedStruct<>>& placements, void* user) noexcept;

} // namespace rocks::level_detail
