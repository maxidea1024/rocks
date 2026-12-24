#pragma once

#include <Abilities/AttributeKey.h>

namespace rocks {

// 수치의 지금 값이 바뀌었다는 알림이다(UE FOnAttributeChangeData — Docs/Design/Abilities 2.3절).
struct AttributeChange {
    AttributeKey attribute{};
    // 앞에 알린 값이다.
    float old = 0.0f;
    float now = 0.0f;
};

} // namespace rocks
