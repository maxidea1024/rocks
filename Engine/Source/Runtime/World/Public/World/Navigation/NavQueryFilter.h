#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/Navigation/NavFilterArea.h>

namespace rocks {

// 모든 다각형 flag를 받는 include 값이다(UE FNavigationFilterFlags 기본).
inline constexpr uint16 NavAllPolyFlags = 0xffff;

// 경로·투영·raycast·임의 점 질의의 filter다(Docs/Design/Navigation 3.6절 — UE
// UNavigationQueryFilter·FRecastQueryFilter). navmesh 기본 filter(area 표의 기본 비용, Null
// 제외)에서 시작해 areas를 차례로 적용한다(같은 area가 여러 번이면 뒤의 것이 이긴다). 다각형은 flag
// & includeFlags ≠ 0이고 flag & excludeFlags = 0이며 area 비용이 FLT_MAX 미만일 때 지난다.
//
// 질의는 filter를 포인터로 받는다(null이면 navmesh 기본 filter). 호출 동안 살아 있어야 하고 질의는
// 고치지 않는다. 오류: 모르는 area 이름·비유한 덮어쓰기 값은 질의 Invalid(Warning은 navmesh마다 한
// 번).
//
// 사용 예:
//   NavQueryFilter filter(allocator);
//   NavFilterArea road;
//   road.area = roadName;
//   road.overrideTravelCost = true;
//   road.travelCostOverride = 1.0f;
//   (void)filter.areas.TryPushBack(road);
//   NavPathQuery query;
//   query.filter = &filter;
ROCKS_STRUCT()
struct NavQueryFilter {
    ROCKS_GENERATED_BODY()

    // areas 배열이 쓸 할당기다(filter를 쥔 객체의 할당기 — 질의는 할당하지 않는다).
    explicit NavQueryFilter(Allocator& allocator) noexcept : areas(allocator) {
    }

    // source의 값을 복사한다(할당기는 그대로). 오류: OutOfMemory(areas는 빈 채로 남고 flag는
    // 바뀐다 — 쓰는 쪽은 실패한 사본을 쓰지 않는다). 자기 자신은 아무것도 하지 않는다.
    // 예: if (!copy.TryCopyFrom(*request.filter)) { ... }
    Result<void> TryCopyFrom(const NavQueryFilter& source) noexcept {
        if (&source == this) {
            return Result<void>::Success();
        }

        areas.Clear();
        includeFlags = source.includeFlags;
        excludeFlags = source.excludeFlags;
        return areas.TryAppend(source.areas.View());
    }

    // area 덮어쓰기다(차례로 적용).
    ROCKS_PROPERTY(Edit, Category = "Filter", ElementTitle = "area")
    Array<NavFilterArea> areas;
    // 지나는 다각형 flag다(하나라도 겹쳐야 한다).
    ROCKS_PROPERTY(Edit, Category = "Filter")
    uint16 includeFlags = NavAllPolyFlags;
    // 지나지 않는 다각형 flag다(하나라도 겹치면 뺀다).
    ROCKS_PROPERTY(Edit, Category = "Filter")
    uint16 excludeFlags = 0;
};

} // namespace rocks
