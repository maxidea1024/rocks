#pragma once

#include <Font/FontEnums.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기기 설정이 고른 거리장 방식을 이 face에서만 바꾸는 표다(UE
// FFontFacePlatformRasterizationOverrides — Docs/Design/Font 4.2절). 예: 획이 복잡해 Msdf에서
// 깨지는 글꼴은 msdf = Sdf로 둔다.
ROCKS_STRUCT()
struct FontRasterModeOverride {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Override for Sharp",
                   Help = "Mode to use when the platform asks for multi-channel distance fields.")
    FontRasterMode msdf = FontRasterMode::Msdf;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Override for Smooth",
                   Help = "Mode to use when the platform asks for single-channel distance fields.")
    FontRasterMode sdf = FontRasterMode::Sdf;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Override for Fast",
                   Help = "Mode to use when the platform asks for approximate distance fields.")
    FontRasterMode sdfApproximation = FontRasterMode::SdfApproximation;

    friend bool operator==(const FontRasterModeOverride&,
                           const FontRasterModeOverride&) noexcept = default;
};

} // namespace rocks
