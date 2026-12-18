#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// primitive 하나의 굽기 설정이다(UE FLightmassPrimitiveSettings 가운데 Ignis가 쓰는 칸 —
// Docs/Design/Ignis 4.2·14.8.1절). PrimitiveComponent::lightBakeSettings(EditorOnly)의 형이다.
// boost는 유한하고 0 이상이어야 한다(PrimitiveComponent::SetLightBakeSettings가 검사한다 — UE는
// 하한이 없지만 음수 boost는 음의 빛이라 거부한다, 15.2절).
ROCKS_STRUCT()
struct LightBakePrimitiveSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Lighting",
                   Help = "Both sides of the surface receive baked lighting.")
    bool useTwoSidedLighting = false;
    ROCKS_PROPERTY(Edit, Category = "Lighting",
                   Help = "Cast shadows only from indirect lighting, not from direct light.")
    bool shadowIndirectOnly = false;
    ROCKS_PROPERTY(Edit, Category = "Lighting",
                   Help = "Use the emissive of the material as a light source in the bake.")
    bool useEmissiveForStaticLighting = false;
    ROCKS_PROPERTY(Edit, Category = "Lighting", Min = 0, SliderMax = 4,
                   Help = "Multiplier of the material diffuse in the bake.")
    float diffuseBoost = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Lighting", Min = 0, SliderMax = 4,
                   Help = "Multiplier of the material emissive in the bake.")
    float emissiveBoost = 1.0f;

    friend bool operator==(const LightBakePrimitiveSettings&,
                           const LightBakePrimitiveSettings&) noexcept = default;
};

} // namespace rocks
