#pragma once

#include <Core/Math/MathUtility.h>
#include <Meta/Annotations.h>

namespace rocks {

// 겹침을 확인할 사용자의 크기다(UE FSmartObjectUserCapsuleParams — Docs/Design/SmartObject 5.2절).
// 발밑에서 stepHeight까지는 넘어갈 수 있다고 보고 확인하지 않는다.
ROCKS_STRUCT(ScriptType)
struct SmartObjectUserCapsule {
    ROCKS_GENERATED_BODY()

    // 확인에 쓸 수 있는 크기인지다. 높이가 지름보다 작은 것은 쓸 때 지름으로 맞춘다.
    bool IsValid() const noexcept {
        return math::IsFinite(radius) && math::IsFinite(height) && math::IsFinite(stepHeight) &&
               radius > 0.0f && height > 0.0f && stepHeight >= 0.0f;
    }

    // 셋 다 cm다. 높이는 발밑에서 머리끝까지다.
    ROCKS_PROPERTY(Edit, Category = "Capsule", Min = 0, Units = "Centimeters") float radius = 35.0f;
    ROCKS_PROPERTY(Edit, Category = "Capsule", Min = 0, Units = "Centimeters")
    float height = 180.0f;
    ROCKS_PROPERTY(Edit, Category = "Capsule", Min = 0, Units = "Centimeters")
    float stepHeight = 50.0f;
};

} // namespace rocks
