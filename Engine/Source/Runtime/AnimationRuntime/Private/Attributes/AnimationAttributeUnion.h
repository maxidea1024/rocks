#pragma once

#include "AnimationAttributeSetAccess.h"
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Result.h>

// 열쇠 순으로 정렬한 두 목록의 합집합이다(Docs/Design/AnimationRuntime 10.3절).
namespace rocks::animation_runtime_detail {

// entries에 source의 열쇠를 모두 넣고, 칸마다 뒤에서부터 visit(칸, 원래 있었는지, source의 속성
// 또는 nullptr)를 부른다. 새 칸은 열쇠만 적힌 기본값이다. 할당에 실패하면 entries는 그대로고
// visit를 부르지 않는다. source는 entries에 든 것이 아니어야 한다.
template <typename Entry, typename Visit>
Result<void> UniteWithAnimationAttributes(Array<Entry>& entries,
                                          Span<const AnimationAttribute> source,
                                          const Visit& visit) noexcept {
    const usize ownCount = entries.Size();
    usize shared = 0;
    for (usize i = 0, j = 0; i < ownCount && j < source.Size();) {
        if (entries[i].key == source[j].key) {
            ++shared;
            ++i;
            ++j;
        } else if (AnimationAttributeKeyLess(entries[i].key, source[j].key)) {
            ++i;
        } else {
            ++j;
        }
    }

    const usize count = ownCount + source.Size() - shared;
    if (auto resized = entries.TryResize(count); !resized) {
        return resized;
    }

    // 쓰는 칸은 늘 읽는 칸과 같거나 뒤다.
    usize own = ownCount;
    usize other = source.Size();
    for (usize place = count; place > 0;) {
        --place;
        const bool hasOwn =
            own > 0 &&
            (other == 0 || !AnimationAttributeKeyLess(entries[own - 1].key, source[other - 1].key));
        const bool hasOther =
            other > 0 && (!hasOwn || entries[own - 1].key == source[other - 1].key);
        if (hasOwn) {
            --own;
            if (own != place) {
                entries[place] = Move(entries[own]);
            }
        } else {
            entries[place] = Entry{};
            entries[place].key = source[other - 1].key;
        }

        if (hasOther) {
            --other;
        }

        visit(entries[place], hasOwn, hasOther ? &source[other] : nullptr);
    }

    return Result<void>::Success();
}

} // namespace rocks::animation_runtime_detail
