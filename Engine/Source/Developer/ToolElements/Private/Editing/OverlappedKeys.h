#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::ui {

// 시간이 이만큼보다 가까운 두 키는 겹친 키다(UE KINDA_SMALL_NUMBER).
inline constexpr double KeyOverlapTime = 1.0e-4;

// 끌기로 겹친 키 가운데 지울 것을 고른다(Docs/Design/UiToolkit 53.12.4절 규칙 4). 시간이 이어서
// 겹친 묶음마다 옮긴 키 가운데 마지막 하나만 남긴다. 옮긴 키가 없는 묶음은 건드리지 않는다. 함께
// 옮긴 두 키가 옮기기 전에도 이만큼 가까웠으면 이 끌기가 겹치게 한 것이 아니므로 둘 다 남긴다.
//
// count개의 키는 시간 순서다. timeAt(i)는 지금 시간, movedFrom(i)는 이번에 옮긴 키의 처음
// 시간(옮기지 않았으면 빔)이다. remove(i)는 지울 키마다 한 번 불리고(순서는 정하지 않는다)
// Result<void>를 돌려준다(실패하면 멈춘다).
template <typename TimeAt, typename MovedFrom, typename Remove>
Result<void> VisitOverlappedKeys(usize count, TimeAt&& timeAt, MovedFrom&& movedFrom,
                                 Remove&& remove) noexcept {
    for (usize begin = 0; begin < count;) {
        usize end = begin + 1;
        bool moved = movedFrom(begin).HasValue();
        while (end < count && timeAt(end) - timeAt(end - 1) <= KeyOverlapTime) {
            moved = movedFrom(end).HasValue() || moved;
            ++end;
        }

        // 바로 앞의 옮긴 키다. 다음 옮긴 키가 새로 겹쳤으면 지운다.
        usize previous = count;
        for (usize i = begin; moved && i < end; ++i) {
            const Optional<double> from = movedFrom(i);
            usize removed = i;
            if (from) {
                const bool wasNear =
                    previous != count && math::Abs(*from - *movedFrom(previous)) <= KeyOverlapTime;
                removed = wasNear ? count : previous;
                previous = i;
            }

            if (removed == count) {
                continue;
            }

            if (Result<void> done = remove(removed); !done) {
                return done;
            }
        }

        begin = end;
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
