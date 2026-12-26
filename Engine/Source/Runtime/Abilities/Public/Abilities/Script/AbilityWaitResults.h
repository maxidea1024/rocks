#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>

namespace rocks::detail {

// 기다리기 객체가 가진, 아직 꺼내지 않은 결과다(Docs/Design/Abilities 9.5절). 오래된 것이 앞이다.
template <class T>
class AbilityWaitResults {
public:
    explicit AbilityWaitResults(Allocator& allocator) noexcept : values_(allocator) {
    }

    // 반환: 자리가 없어 오래된 것을 버렸는지다. 오류: 할당 실패.
    Result<bool> Add(T&& value) noexcept {
        const bool isFull = values_.Size() == AbilityWait::MaxResults;
        if (isFull) {
            (void)values_.TryRemoveAt(0);
        }

        const auto added = values_.TryPushBack(Move(value));
        return added ? Result<bool>::Success(isFull) : Result<bool>::Failure(added.Error());
    }

    // 마지막 결과다. 없으면 null이다.
    const T* Last() const noexcept {
        return values_.IsEmpty() ? nullptr : &values_.Last();
    }

    Allocator& GetAllocator() const noexcept {
        return values_.GetAllocator();
    }

    // 모두 꺼낸다.
    Array<T> Take() noexcept {
        Array<T> taken = Move(values_);
        return taken;
    }

private:
    Array<T> values_;
};

// record가 결과를 넣는 길이다.
struct AbilityWaitAccess {
    template <class Wait>
    static auto& ResultsOf(Wait& wait) noexcept {
        return wait.results_;
    }
};

} // namespace rocks::detail
