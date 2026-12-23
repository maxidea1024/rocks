#pragma once

#include <Core/Result.h>

namespace rocks::ui {

// 시간이 이만큼보다 가까운 두 키는 겹친 키다(UE KINDA_SMALL_NUMBER).
inline constexpr double KeyOverlapTime = 1.0e-4;

// 끌기로 겹친 키 가운데 지울 것을 고른다(Docs/Design/UiToolkit 53.12.4절 규칙 4). 시간이 이어서
// 겹친 묶음마다 옮긴 키 가운데 마지막 하나만 남긴다. 옮긴 키가 없는 묶음은 건드리지 않는다.
//
// count개의 키는 시간 순서다. timeAt(i)는 시간, isMoved(i)는 이번에 옮긴 키인지, remove(i)는 지울
// 키마다 불리고 Result<void>를 돌려준다(실패하면 멈춘다).
template <typename TimeAt, typename IsMoved, typename Remove>
Result<void> VisitOverlappedKeys(usize count, TimeAt&& timeAt, IsMoved&& isMoved,
                                 Remove&& remove) noexcept {
    for (usize begin = 0; begin < count;) {
        usize end = begin + 1;
        usize kept = isMoved(begin) ? begin : count;
        while (end < count && timeAt(end) - timeAt(end - 1) <= KeyOverlapTime) {
            kept = isMoved(end) ? end : kept;
            ++end;
        }

        for (usize i = begin; kept != count && i < end; ++i) {
            if (i == kept) {
                continue;
            }

            if (Result<void> removed = remove(i); !removed) {
                return removed;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
