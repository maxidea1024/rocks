#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>

namespace rocks::ui {

// 편집마다 뒤 원소를 옮긴 수가 이만큼 쌓이면(여러 곳을 한 번에 바꾸는 편집), 하나씩 따라가지 않고
// 한 번에 다시 만드는 편이 빠르다.
inline constexpr usize SpliceMoveLimit = usize{1} << 20;

// array의 [index, index + removed)를 inserted로 바꾼다(inserted는 옮겨져 빈다). 실패하지 않게
// 호출자가 먼저 TryEnsureCapacity(Size() - removed + inserted.Size())를 해 둔다. 뒤 원소는 한 번에
// 옮기므로 여러 개를 넣어도 비용은 배열 크기에 한 번만 비례한다.
template <typename T>
void SpliceArray(Array<T>& array, usize index, usize removed, Span<T> inserted) noexcept {
    const usize common = removed < inserted.Size() ? removed : inserted.Size();
    for (usize i = 0; i < common; ++i) {
        array[index + i] = Move(inserted[i]);
    }

    if (removed > common) {
        (void)array.TryRemoveAt(index + common, removed - common);
        return;
    }

    if (inserted.Size() == common) {
        return;
    }

    const usize gap = index + common;
    const usize tail = array.Size();
    for (usize i = common; i < inserted.Size(); ++i) {
        (void)array.TryPushBack(Move(inserted[i]));
    }

    // 끝에 붙인 것을 gap으로 돌린다(세 번 뒤집기).
    const auto reverse = [&array](usize begin, usize end) noexcept {
        while (begin + 1 < end) {
            --end;
            T held = Move(array[begin]);
            array[begin] = Move(array[end]);
            array[end] = Move(held);
            ++begin;
        }
    };
    reverse(gap, tail);
    reverse(tail, array.Size());
    reverse(gap, array.Size());
}

} // namespace rocks::ui
