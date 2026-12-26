#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

namespace detail {
struct AbilityWatchFlag;
template <class Key, class Event>
class AbilityWatchList;
} // namespace detail

// AbilitySystemComponent가 바뀜을 알리는 함수의 등록 하나다(Docs/Design/Abilities 2.3절). 이동만
// 되고, 사라지거나 Reset하면 그 순간부터 부르지 않는다. 함수 안에서 자기 handle을 놓아도 된다.
// 컴포넌트보다 오래 살아도 된다. 다만 World가 쓰는 allocator의 메모리를 조금 쥐므로 그
// allocator보다는 먼저 놓는다.
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_ABILITIES_API AbilityWatchHandle {
public:
    AbilityWatchHandle() noexcept = default;
    ~AbilityWatchHandle();
    AbilityWatchHandle(AbilityWatchHandle&& other) noexcept;
    AbilityWatchHandle& operator=(AbilityWatchHandle&& other) noexcept;
    AbilityWatchHandle(const AbilityWatchHandle&) = delete;
    AbilityWatchHandle& operator=(const AbilityWatchHandle&) = delete;

    // 아직 부르는 등록인지다. 컴포넌트가 World를 떠났으면 거짓이다.
    bool IsValid() const noexcept;

    // 등록을 지금 푼다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    template <class Key, class Event>
    friend class detail::AbilityWatchList;

    WeakPtr<detail::AbilityWatchFlag> flag_;
};

} // namespace rocks
