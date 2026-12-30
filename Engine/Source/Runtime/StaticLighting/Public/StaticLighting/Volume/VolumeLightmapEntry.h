#pragma once

#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <StaticLighting/Volume/VolumeLightmapData.h>

namespace rocks {

// LevelLightingData의 볼륨 라이트맵 한 몫이다(Docs/Design/Ignis 9.5.2·14.6.3절 — UE
// UMapBuildDataRegistry의 Level Guid → 볼륨 자료 맵). volumes의 원소이고 levelInstance
// 오름차순(GuidLess)이다.
//
// - levelInstance: 비면 이 자료를 가진 Level 자신의 몫, 아니면 그 Level 인스턴스의 몫(인스턴스
//   결과는 주 Level의 자료에 든다 — 9.6절).
// - data: 볼륨 라이트맵.
ROCKS_STRUCT()
struct VolumeLightmapEntry {
    ROCKS_GENERATED_BODY()

    explicit VolumeLightmapEntry(Allocator& allocator) noexcept : data(allocator) {
    }

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") Guid levelInstance;
    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Volumetric Lightmap") VolumeLightmapData data;
};

} // namespace rocks
