#pragma once

#include <Core/Containers/Array.h>

namespace rocks::net {

// 한 번만 알릴 것을 told에 적는다. 처음 보는 값이면 적고 참이다. 적을 메모리가 없으면 다음에도
// 참이다.
template <class T>
bool RememberFirst(Array<T>& told, const T& value) noexcept {
    if (told.Contains(value)) {
        return false;
    }

    (void)told.TryPushBack(value);
    return true;
}

} // namespace rocks::net
