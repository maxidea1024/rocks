#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <StateTree/Considerations/StateTreeEnumValueScorePair.h>

namespace rocks {

// enum 하나의 열거자마다 줄 점수다(UE FStateTreeEnumValueScorePairs). 같은 값을 두 번 두면 컴파일
// Error다.
ROCKS_STRUCT()
struct StateTreeEnumValueScorePairs {
    ROCKS_GENERATED_BODY()

    explicit StateTreeEnumValueScorePairs(Allocator& allocator) noexcept : pairs(allocator) {
    }

    // 어느 enum의 값인지다(타입 id).
    ROCKS_PROPERTY(Edit, Category = "Score") Guid enumType;
    ROCKS_PROPERTY(Edit, Category = "Score") Array<StateTreeEnumValueScorePair> pairs;
};

} // namespace rocks
