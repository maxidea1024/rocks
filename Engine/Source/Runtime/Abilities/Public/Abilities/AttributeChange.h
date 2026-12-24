#pragma once

#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeKey.h>
#include <Core/Optional.h>

namespace rocks {

// 수치의 지금 값이 바뀌었다는 알림이다(UE FOnAttributeChangeData — Docs/Design/Abilities 2.3절).
struct AttributeChange {
    AttributeKey attribute{};
    // 앞에 알린 값이다.
    float old = 0.0f;
    float now = 0.0f;
    // 앞의 알림 뒤로 바탕값을 마지막에 바꾼 효과다. 살아 있는 변경만 바뀌었거나 마지막에 코드가
    // 바꿨으면 비었다.
    Optional<AttributeCause> cause{};
};

} // namespace rocks
