#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Edit Skin Weights의 방식 하나가 기억하는 붓이다(UE FSkinWeightBrushConfig).
ROCKS_STRUCT()
struct EditSkinWeightsBrush {
    ROCKS_GENERATED_BODY()

    explicit EditSkinWeightsBrush(Allocator& allocator, float defaultStrength = 1.0f) noexcept
        : strength(defaultStrength) {
        (void)allocator;
    }

    // 반지름(cm)이다. 방식끼리 나눠 쓰는 동안은 EditSkinWeightsToolSettings::radius가 쓰인다.
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0.01, SliderMax = 20,
                   Help = "The radius of the brush in scene units.")
    float radius = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0, Max = 1,
                   Help = "The strength of the effect on the weights. Exact effect depends on the "
                          "Brush mode.")
    float strength = 1.0f;
    // 0이면 가장자리까지 같은 세기이고, 1이면 가운데부터 줄어든다.
    ROCKS_PROPERTY(Edit, Category = "Brush", Min = 0, Max = 1,
                   Help = "At 0, the brush has no falloff. At 1 it has exponential falloff.")
    float falloff = 1.0f;
};

} // namespace rocks::editor
