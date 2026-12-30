#pragma once

#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AbilityTemplateSet;

namespace detail {
class AbilityTemplateStore;
struct AbilityTemplateLoad;
struct AbilityTemplateWaiter;
} // namespace detail

// 읽는 중이거나 다 읽은 효과 사본을 쥔다(Docs/Design/Abilities 3.4절). 살아 있는 동안 사본이
// 메모리에 남아 에셋으로 바로 적용할 수 있다. 다 놓으면 읽던 것은 그만둔다. 이미 만든 적용 값과
// 붙은 효과는 사본을 스스로 쥐므로 영향이 없다.
//
// 사용 예(무기를 들 때 그 무기의 효과를 미리 읽는다):
//   auto lease = abilities.Preload(weapon.burn);
//   if (lease) { burn_ = Move(lease.Value()); }
//   ...
//   if (burn_.IsReady()) { (void)abilities.ApplyEffect(weapon.burn); }
//
// 스레드: World의 게임 스레드 전용이다. World보다 오래 살아도 되지만, World가 쓰던 allocator와 태그
// 사전보다는 먼저 놓는다. 엔진의 World면 Engine보다 먼저다.
class ROCKS_ABILITIES_API AbilityTemplateLease {
public:
    // 준비되었으면 None, 아니면 읽지 못한 까닭을 받는다.
    using Finished = Function<void(ErrorCode)>;

    // 빈 lease다.
    AbilityTemplateLease() noexcept;
    ~AbilityTemplateLease();
    AbilityTemplateLease(AbilityTemplateLease&& other) noexcept;
    AbilityTemplateLease& operator=(AbilityTemplateLease&& other) noexcept;
    AbilityTemplateLease(const AbilityTemplateLease&) = delete;
    AbilityTemplateLease& operator=(const AbilityTemplateLease&) = delete;

    // Preload가 준 lease인지다.
    bool IsValid() const noexcept {
        return static_cast<bool>(load_);
    }

    // 읽은 에셋이다. 빈 lease면 null이다.
    AssetId Asset() const noexcept;

    // 읽기가 끝났는지다. 실패한 것도 끝난 것이다. 빈 lease는 거짓이다.
    bool IsFinished() const noexcept;

    // 사본을 쓸 수 있는지다.
    bool IsReady() const noexcept;

    // 읽지 못한 까닭이다. 읽는 중이거나 준비되었으면 None이다. World가 먼저 끝났으면
    // ShuttingDown이다.
    ErrorCode Error() const noexcept;

    // 준비된 사본이다. 아니면 null이다.
    SharedPtr<const AbilityTemplateSet> Templates() const noexcept;

    // 읽기가 끝나면 function을 한 번 부른다. 부르는 때는 프레임의 시작이고 World의 객체를 빌려 쓰는
    // 중이 아니다. 이미 끝난 lease면 기다리지 않고 이 함수 안에서 바로 부른다. World가 먼저 끝난
    // lease면 그때 ShuttingDown을 받는다. 걸어 둔 채로 lease를 놓거나 World가 끝나면 부르지 않고
    // 함수를 놓는다. lease 하나에 하나만 걸린다. 오류: 빈 lease나 빈 함수면 InvalidArgument, 이미
    // 걸었으면 AlreadyExists, 할당 실패.
    Result<void> OnFinished(Finished&& function) noexcept;

    // 놓는다. 빈 lease가 된다.
    void Reset() noexcept;

private:
    friend class detail::AbilityTemplateStore;

    AbilityTemplateLease(SharedPtr<detail::AbilityTemplateLoad> load,
                         Allocator& allocator) noexcept;

    SharedPtr<detail::AbilityTemplateLoad> load_;
    SharedPtr<detail::AbilityTemplateWaiter> waiter_;
    Allocator* allocator_ = nullptr;
};

} // namespace rocks
