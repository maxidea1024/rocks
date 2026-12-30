#pragma once

#include <Meta/Annotations.h>

// 변위와 tessellation의 속성 묶음이다(Docs/Design/Polyte 9장). Polyte로 그리는 메시에만 효과가
// 있다. enableTessellation은 셰이더를 바꾸고, 나머지는 머티리얼 인스턴스마다 셰이더를 다시 쿠킹하지
// 않고 바꿀 수 있다. 기본값은 UE FDisplacementScaling·
// FDisplacementFadeRange(RE/Classes/Engine/EngineTypes.h:3444–3510)와 같다.
namespace rocks::material {

ROCKS_STRUCT()
struct MaterialDisplacementTraits {
    ROCKS_GENERATED_BODY()

    // UE bEnableTessellation.
    ROCKS_PROPERTY(Edit, Category = "Polyte") bool enableTessellation = false;
    // 크기(cm)와 중립 높이(UE DisplacementScaling).
    ROCKS_PROPERTY(Edit, Category = "Polyte", EnableIf = "enableTessellation", Min = 0,
                   DisplayName = "Displacement Magnitude")
    float magnitude = 4.0f;
    ROCKS_PROPERTY(Edit, Category = "Polyte", EnableIf = "enableTessellation", Min = 0, Max = 1,
                   DisplayName = "Displacement Center")
    float center = 0.5f;
    // 화면 크기에 따른 감쇠(UE bEnableDisplacementFade·DisplacementFadeRange, 픽셀).
    ROCKS_PROPERTY(Edit, Category = "Polyte", InlineToggle) bool enableFade = false;
    ROCKS_PROPERTY(Edit, Category = "Polyte", EnableIf = "enableFade", Min = 0.0001,
                   DisplayName = "Start Fade Size (Pixels)")
    float fadeStartSizePixels = 4.0f;
    ROCKS_PROPERTY(Edit, Category = "Polyte", EnableIf = "enableFade", Min = 0.0001,
                   DisplayName = "End Fade Size (Pixels)")
    float fadeEndSizePixels = 1.0f;
};

} // namespace rocks::material
