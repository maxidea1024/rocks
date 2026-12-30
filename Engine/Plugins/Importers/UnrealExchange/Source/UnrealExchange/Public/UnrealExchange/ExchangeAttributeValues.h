#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 교환 묶음에서 읽은 애니메이션 속성 하나의 키다(Docs/Design/UnrealExchange 7.2절 9번).
// ClipImportAttribute가 가리킨다. 옮겨도 배열의 자리는 그대로다. 글은 묶음의 문서를 가리킨다.
struct ExchangeAttributeValues {
    explicit ExchangeAttributeValues(Allocator& allocator) noexcept
        : times(allocator), numbers(allocator), integers(allocator), texts(allocator) {
    }

    Array<float> times;
    Array<float> numbers;
    Array<int32> integers;
    Array<StringView> texts;
};

} // namespace rocks
