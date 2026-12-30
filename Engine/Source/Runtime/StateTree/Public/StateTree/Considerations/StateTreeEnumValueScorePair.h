#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 열거자 값 하나의 점수다(UE FStateTreeEnumValueScorePair).
ROCKS_STRUCT()
struct StateTreeEnumValueScorePair {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Score") int64 value = 0;
    // 실행기가 [0, 1]로 자른다.
    ROCKS_PROPERTY(Edit, Category = "Score") float score = 0.0f;
};

} // namespace rocks
