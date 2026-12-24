#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 수치 하나의 값이다(UE FGameplayAttributeData — Docs/Design/Abilities 2.1절). AttributeSet의
// 필드로 둔다. 읽기만 한다. 바꾸는 것은 AbilitySystemComponent다.
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Category = "Health") AttributeValue health{100.0f, 100.0f};
ROCKS_STRUCT(ScriptType)
struct AttributeValue {
    ROCKS_GENERATED_BODY()

    // 영구히 바뀐 결과다. 피해를 받으면 체력의 바탕값이 준다. 묶음의 처음 값은 이 칸에 적는다.
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "Attribute", DisplayName = "Base Value")
    float baseValue = 0.0f;
    // 바탕값에 살아 있는 효과의 변경을 모두 더한 값이다. 컴포넌트가 센다.
    ROCKS_PROPERTY(ReadOnly, ScriptReadOnly) float currentValue = 0.0f;
};

} // namespace rocks
