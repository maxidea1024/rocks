#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>

// 레벨 본문 Entity ID 목록의 정렬 순서와 찾기다. crossLevelEntities·entityLevels는 (high, low)
// 순이다(LevelPackage 04-CookDuplicateReferences.ko.md 4.4절, LevelBody.cpp와 같다). 쿠킹과 복제
// hook이 함께 쓴다.
namespace rocks::level_entity_order {

// (high, low) 사전 순이다.
inline bool Less(const Guid& left, const Guid& right) noexcept {
    return left.high != right.high ? left.high < right.high : left.low < right.low;
}

// 정렬된 sorted에 entity가 있는지다(이분 탐색).
inline bool Contains(Span<const Guid> sorted, const Guid& entity) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (Less(sorted[middle], entity)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < sorted.Size() && sorted[low] == entity;
}

} // namespace rocks::level_entity_order
