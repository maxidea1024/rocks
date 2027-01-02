#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// 닿으면 휘는 식생이 얼마나 쉽게 휘고 얼마나 빨리 돌아오는지다(Docs/Design/Foliage 14.3절 — UE
// AInteractiveFoliageActor의 값과 기본값).
//
// 사용 예(잘 휘고 오래 흔들리는 갈대):
//   FoliageSpringSettings reed;
//   reed.touchImpulseScale = 20.0f;
//   reed.damping = 0.8f;
ROCKS_STRUCT()
struct ROCKS_FOLIAGE_API FoliageSpringSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 음수가 있으면 InvalidArgument.
    static Result<void> Validate(const FoliageSpringSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "How strongly damage bends the foliage.")
    float damageImpulseScale = 20.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "How strongly actors that walk through bend the foliage.")
    float touchImpulseScale = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "How strongly the foliage is pulled back to its rest position.")
    float stiffness = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "Additional pull that grows with the square of the distance. It limits "
                          "how far strong forces bend the foliage.")
    float stiffnessQuadratic = 0.3f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0, SliderMax = 20,
                   Help = "How quickly the foliage stops swinging.")
    float damping = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "Largest force one hit applies.")
    float maxDamageImpulse = 100000.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0,
                   Help = "Largest force one touching actor applies.")
    float maxTouchImpulse = 1000.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage Physics", Min = 0, Help = "Largest sum of all forces.")
    float maxForce = 100000.0f;
};

} // namespace rocks
