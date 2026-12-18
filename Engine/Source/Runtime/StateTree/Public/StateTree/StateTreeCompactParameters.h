#pragma once

#include <Meta/Annotations.h>
#include <Object/PropertyBag.h>

namespace rocks {

// 상태 매개변수 자리 형식이다(UE FCompactStateTreeParameters — Docs/Design/StateTree 3.8절). 상태
// 마다 활성 자리 첫 칸이고 SR2 전에는 빈 묶음이다.
ROCKS_STRUCT()
struct ROCKS_STATETREE_API StateTreeCompactParameters {
    ROCKS_GENERATED_BODY()

    // 매개변수 값이다(UE Parameters).
    ROCKS_PROPERTY() PropertyBag parameters;
};

} // namespace rocks
