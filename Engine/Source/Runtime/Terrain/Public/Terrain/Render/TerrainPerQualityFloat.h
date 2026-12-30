#pragma once

#include <Core/Containers/Array.h>
#include <Meta/Annotations.h>
#include <Terrain/Render/TerrainQualityValue.h>

namespace rocks {

// 품질 수준마다 다를 수 있는 실수 값이다(Docs/Design/Terrain 3.10.1절 — UE FPerQualityLevelFloat).
// 수준의 항목이 없으면 defaultValue다(이웃 수준에서 가져오지 않는다 — UE
// GetValueForQualityLevel과 같다). 같은 수준이 여럿이면 첫 항목이다.
//
// 사용 예:
//   const float screenSize = terrain.scalableLod0ScreenSize.ValueFor(quality);
ROCKS_STRUCT()
struct TerrainPerQualityFloat {
    ROCKS_GENERATED_BODY()

    explicit TerrainPerQualityFloat(Allocator& allocator) noexcept : levels(allocator) {
    }

    TerrainPerQualityFloat(Allocator& allocator, float value) noexcept
        : defaultValue(value), levels(allocator) {
    }

    // 항목이 없는 품질 수준의 값이다(UE Default).
    ROCKS_PROPERTY(Edit, Category = "Quality", DisplayName = "Default",
                   Help = "Value used by quality levels without their own value.")
    float defaultValue = 0.0f;

    // 품질 수준별 값이다(UE PerQuality).
    ROCKS_PROPERTY(Edit, Category = "Quality", DisplayName = "Per Quality",
                   Help = "Values of individual quality levels.")
    Array<TerrainQualityValue> levels;

    // 품질 수준의 값이다.
    float ValueFor(int32 quality) const noexcept {
        for (const TerrainQualityValue& level : levels) {
            if (level.quality == quality) {
                return level.value;
            }
        }

        return defaultValue;
    }
};

} // namespace rocks
