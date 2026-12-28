#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>

// 마지막으로 찾은 것이 맨 뒤인 목록이다.
namespace rocks::recent_list {

// index의 것을 맨 뒤로 옮긴다. 나머지의 차례는 그대로다.
template <class T>
void MoveToEnd(Array<T>& items, usize index) noexcept {
    T moved(Move(items[index]));
    for (; index + 1 < items.Size(); ++index) {
        items[index] = Move(items[index + 1]);
    }

    items[index] = Move(moved);
}

} // namespace rocks::recent_list
