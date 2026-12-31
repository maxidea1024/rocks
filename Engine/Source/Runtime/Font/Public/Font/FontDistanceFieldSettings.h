#pragma once

#include <Font/FontDistanceFieldPpem.h>
#include <Font/FontRasterModeOverride.h>
#include <Meta/Annotations.h>

namespace rocks {

// face 하나의 거리장 래스터 설정이다(Docs/Design/Font 4.2절, UE UFontFace의 Distance Field 묶음).
// 거리장으로 그린 글자는 한 번 만들어 여러 크기에 쓰고 확대해도 흐려지지 않는다.
//
// 스레드: 값 타입이다.
ROCKS_STRUCT()
struct FontDistanceFieldSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Distance Field",
                   DisplayName = "Enable Distance Field Rendering",
                   Help = "Draw the glyphs of this face from distance fields when the platform "
                          "supports it.")
    bool enabled = false;
    // Sdf와 SdfApproximation의 해상도다.
    ROCKS_PROPERTY(Edit, Category = "Distance Field",
                   DisplayName = "Single-Channel Distance Field Resolution (px/em)",
                   ShowIf = "enabled",
                   Help = "Pixels per em of single-channel distance fields for each quality level.")
    FontDistanceFieldPpem sdfPpem{32, 48, 64};
    ROCKS_PROPERTY(Edit, Category = "Distance Field",
                   DisplayName = "Multi-Channel Distance Field Resolution (px/em)",
                   ShowIf = "enabled",
                   Help = "Pixels per em of multi-channel distance fields for each quality level.")
    FontDistanceFieldPpem msdfPpem{32, 40, 56};
    ROCKS_PROPERTY(Edit, Category = "Distance Field", DisplayName = "Override Platform Mode",
                   ShowIf = "enabled",
                   Help = "Replace the distance field mode the platform chose, for this face only.")
    bool overrideModes = false;
    ROCKS_PROPERTY(Edit, Category = "Distance Field", ShowIf = "enabled && overrideModes")
    FontRasterModeOverride modeOverride;

    friend bool operator==(const FontDistanceFieldSettings&,
                           const FontDistanceFieldSettings&) noexcept = default;
};

} // namespace rocks
