#pragma once

#include <UiCore/Geometry.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 원호의 각도는 도 단위다. 균등 분배에서는 부채꼴을 항목 수로 나누며,
// 전체 원보다 작은 부채꼴은 각 구간의 중앙에 항목을 배치한다.
ROCKS_STRUCT()
struct ROCKS_UIWIDGET_API RadialBoxSettings {
    ROCKS_GENERATED_BODY()
    ROCKS_PROPERTY(Edit, Category = "Items", SliderMin = 0, SliderMax = 360)
    float startingAngle = 0;
    ROCKS_PROPERTY(Edit, Category = "Items", DisplayName = "Distribute Items Evenly")
    bool distributeEvenly = true;
    ROCKS_PROPERTY(Edit, Category = "Items", DisplayName = "Clockwise Order")
    bool clockwise = false;
    ROCKS_PROPERTY(Edit, Category = "Items", Min = 0, Max = 360, EnableIf = "!distributeEvenly")
    float angleBetweenItems = 0;
    ROCKS_PROPERTY(Edit, Category = "Items", DisplayName = "Sector Central Angle", Min = 0,
                   Max = 360, EnableIf = "distributeEvenly")
    float sectorAngle = 360;
    ROCKS_PROPERTY(Edit, Category = "Items", DisplayName = "Margin Size", Min = 0) float margin = 0;

    bool IsValid() const noexcept;
};
} // namespace rocks::ui
