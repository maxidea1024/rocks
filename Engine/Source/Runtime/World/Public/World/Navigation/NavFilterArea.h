#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// query filter의 area 하나 덮어쓰기다(Docs/Design/Navigation 3.6절 — UE FNavigationFilterArea).
// area는 navmesh area 표의 이름이다(NavigationSettings::areas 또는 기본 area "Null"·"Obstacle"·
// "LowHeight"·"Default"). 모르는 이름이면 질의가 Invalid다.
//
// 사용 예:
//   NavFilterArea water;
//   water.area = waterName;
//   water.excluded = true; // 물 area는 지나지 않는다
ROCKS_STRUCT()
struct NavFilterArea {
    ROCKS_GENERATED_BODY()

    // 덮어쓸 area 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "Area name from the navigation area table.")
    Name area;
    // 참이면 이 area의 다각형을 지나지 않는다(이동 비용 FLT_MAX — 덮어쓰기는 보지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Filter")
    bool excluded = false;
    // 참이면 이동 비용(거리당 배율)을 travelCostOverride로 바꾼다(1 미만은 1 — UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Filter")
    bool overrideTravelCost = false;
    ROCKS_PROPERTY(Edit, Category = "Filter", Help = "Travel cost per cm; values below 1 become 1.")
    float travelCostOverride = 1.0f;
    // 참이면 진입 비용(다른 area에서 들어올 때 한 번)을 enteringCostOverride로 바꾼다(음수는 0).
    ROCKS_PROPERTY(Edit, Category = "Filter")
    bool overrideEnteringCost = false;
    ROCKS_PROPERTY(Edit, Category = "Filter",
                   Help = "Fixed cost for entering the area; negative becomes 0.")
    float enteringCostOverride = 0.0f;
};

} // namespace rocks
