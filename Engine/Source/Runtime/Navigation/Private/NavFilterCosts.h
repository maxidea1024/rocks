#pragma once

#include <Base/NumericLimits.h>
#include <Navigation/NavAreaTable.h>

namespace rocks {

struct NavQueryFilter;

namespace navigation {

// 지나지 않는 비용이다(UE DT_UNWALKABLE_POLY_COST).
inline constexpr float NavUnwalkableCost = NumericLimits<float>::Max();
// 다음 다각형이 없음을 뜻하는 Cost의 nextArea 값이다.
inline constexpr int NavNoNextArea = -1;

// query filter의 area 비용·flag 규칙이다(Docs/Design/Navigation 3.6절 NV3b — UE
// FRecastQueryFilter와 dtQueryFilter 인라인 구현). Detour 형식이 없어 시험이 직접 본다 —
// NavDetourFilter가 Detour 가상 함수에서 이 규칙을 부른다. area마다 이동 비용(거리당 배율)·진입
// 비용, include·exclude flag, heuristic 배율에 곱할 가장 낮은 이동 비용 이력(UE lowestAreaCost)을
// 쥔다. 할당하지 않는 값이다.
class ROCKS_NAVIGATION_API NavFilterCosts {
public:
    // 아무 다각형도 지나지 않는 값이다(Reset 전).
    NavFilterCosts() noexcept;

    // navmesh 기본 filter로 되돌린다(UE FRecastQueryFilter::Reset 뒤 area 등록 — area마다 기본
    // 이동·진입 비용, Null 제외, flag 전부 포함).
    void Reset(const NavAreaTable& areas) noexcept;

    // 이동 비용을 바꾸고 가장 낮은 비용 이력을 줄인다(UE setAreaCost). 전제: area < NavMaxAreas.
    void SetTravelCost(usize area, float cost) noexcept;
    void SetEnteringCost(usize area, float cost) noexcept;
    // area를 지나지 않게 한다(UE SetExcludedArea — 이동 비용 FLT_MAX).
    void Exclude(usize area) noexcept;
    void SetFlags(uint16 include, uint16 exclude) noexcept;

    float TravelCost(usize area) const noexcept {
        return travelCost_[area];
    }

    float EnteringCost(usize area) const noexcept {
        return enteringCost_[area];
    }

    uint16 IncludeFlags() const noexcept {
        return includeFlags_;
    }

    uint16 ExcludeFlags() const noexcept {
        return excludeFlags_;
    }

    // 질의 heuristic 배율이다(UE getModifiedHeuristicScale — scale × (이력 > 0이면 이력, 아니면
    // 1)).
    float HeuristicScale(float scale) const noexcept;

    // 다각형을 지날 수 있는지다(UE passInlineFilter — flag & include ≠ 0, flag & exclude = 0,
    // 이동·진입 비용 < FLT_MAX).
    bool Passes(uint16 flags, uint8 area) const noexcept;

    // 모든 area 이동·진입 비용, 가장 낮은 비용 이력, flag가 같으면 참이다(crowd filter 칸 다시 쓰기
    // — 7.6절 NV7b2b1).
    bool operator==(const NavFilterCosts& other) const noexcept;

    // 다각형 area 위 distance 이동 비용이다(UE getInlineCost — 거리 × area 이동 비용 + 다음 다각형
    // area가 다르면 그 area 진입 비용). nextArea가 NavNoNextArea면 다음 다각형이 없다.
    float Cost(float distance, uint8 area, int nextArea) const noexcept;

private:
    float travelCost_[NavMaxAreas];
    float enteringCost_[NavMaxAreas];
    float lowestTravelCost_ = 1.0f;
    uint16 includeFlags_ = 0;
    uint16 excludeFlags_ = 0;
};

// 질의 filter 해석 결과다.
enum class NavFilterResolution : uint8 {
    // 기본 filter를 그대로 쓴다(덮어쓰기·flag 바꿈 없음).
    Default,
    // out에 적용했다.
    Applied,
    // 모르는 area 이름 또는 비유한 덮어쓰기 값이다(질의 Invalid).
    Invalid,
};

// 기본 비용에 질의 filter를 적용한다(UE UNavigationQueryFilter::InitializeFilter — 차례로: 제외면
// Exclude, 아니면 이동 비용 max(1, 값)·진입 비용 max(0, 값), 끝에 include·exclude flag — 이름 없는
// 항목은 건너뛴다). Invalid는 out을 쓰다 만 상태로 둘 수 있다. 로그는 남기지 않는다(호출자가
// navmesh마다 한 번 Warning).
ROCKS_NAVIGATION_API NavFilterResolution ApplyQueryFilter(const NavFilterCosts& base,
                                                          const NavAreaTable& areas,
                                                          const NavQueryFilter& filter,
                                                          NavFilterCosts& out) noexcept;

} // namespace navigation

} // namespace rocks
