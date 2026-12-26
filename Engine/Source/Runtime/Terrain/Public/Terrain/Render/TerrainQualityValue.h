#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 품질 수준 하나의 값이다(Docs/Design/Terrain 3.10.1절 — UE FPerQualityLevelFloat::PerQuality의 한
// 항목). TerrainPerQualityFloat::levels의 원소다.
// 예: (void)scalable.levels.TryPushBack(TerrainQualityValue{0, 0.3f});   // 낮은 품질에서 0.3
ROCKS_STRUCT()
struct TerrainQualityValue {
    ROCKS_GENERATED_BODY()

    // 품질 수준이다(CVar 묶음 quality.terrain의 값 — 0 낮음 … 4 시네마틱).
    ROCKS_PROPERTY(Edit, Category = "Quality", Min = 0, Max = 4,
                   Help = "Terrain quality level (quality.terrain) this value applies to.")
    int32 quality = 0;

    ROCKS_PROPERTY(Edit, Category = "Quality", Help = "Value used at this quality level.")
    float value = 0.0f;
};

} // namespace rocks
