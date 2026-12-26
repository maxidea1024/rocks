#pragma once

#include <Abilities/AttributeCause.h>
#include <Abilities/AttributeKey.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>

namespace rocks {

// 수치의 지금 값이 바뀌었다는 알림이다(UE FOnAttributeChangeData — Docs/Design/Abilities 2.3절).
ROCKS_STRUCT(ScriptType)
struct AttributeChange {
    ROCKS_GENERATED_BODY()

    ROCKS_NATIVE() AttributeKey attribute {};
    // 앞에 알린 값이다.
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float old = 0.0f;
    ROCKS_PROPERTY(Transient, ScriptReadOnly) float now = 0.0f;
    // 앞의 알림 뒤로 바탕값을 마지막에 바꾼 효과다. 살아 있는 변경만 바뀌었거나 마지막에 코드가
    // 바꿨으면 비었다.
    ROCKS_NATIVE() Optional<AttributeCause> cause {};
};

} // namespace rocks
