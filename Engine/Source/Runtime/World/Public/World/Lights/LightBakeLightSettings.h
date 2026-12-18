#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 광원 하나의 굽기 설정이다(UE FLightmassLightSettings·FLightmassDirectionalLightSettings 가운데
// Ignis가 쓰는 칸 — Docs/Design/Ignis 4.2·14.8.1절). LightComponent::lightBakeSettings
// (EditorOnly)의 형이고, 하늘 광원은 갖지 않는다. 나머지 굽기 값(indirectLightingIntensity·
// castStaticShadows·lightSourceAngle 등)은 기존 광원 필드를 그대로 쓴다.
// indirectLightingSaturation은 유한하고 0 이상이어야 한다(LightComponent::SetLightBakeSettings).
ROCKS_STRUCT()
struct LightBakeLightSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Light", Min = 0, SliderMax = 2,
                   Help = "Saturation of the baked indirect lighting. 0 is gray.")
    float indirectLightingSaturation = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Light",
                   Help = "Use area shadows for the baked shadow of a stationary light.")
    bool useAreaShadowsForStationaryLight = false;

    friend bool operator==(const LightBakeLightSettings&,
                           const LightBakeLightSettings&) noexcept = default;
};

} // namespace rocks
