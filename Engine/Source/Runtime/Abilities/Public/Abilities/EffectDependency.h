#pragma once

#include <Abilities/AbilityWatchHandle.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks {

namespace detail {
class ActiveEffectList;
class EffectAttachment;
struct EffectDependencyState;
} // namespace detail

// 직접 짠 크기가 기대는, 효과 밖의 것 하나다(UE FOnExternalGameplayModifierDependencyChange —
// Docs/Design/Abilities 5.5절). 게임이 값과 함께 두고, 값이 바뀌면 알린다. 효과보다 먼저 사라져도
// 된다. 그때는 앞의 크기가 남는다.
//
// 사용 예(밤에 세지는 버프):
//   class NightState { ... EffectDependency changed{allocator}; };
//   EffectDependency* NightPowerRuntime::DependsOn(const EffectCalculationContext& context) const
//       noexcept { return &NightOf(context.Target().GetWorld()).changed; }
//   ...
//   isNight = true;
//   changed.Notify();   // 밤에 기대는 효과의 크기를 다시 센다
//
// 스레드: 그것을 쓰는 World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API EffectDependency {
public:
    explicit EffectDependency(Allocator& allocator) noexcept;
    ~EffectDependency();

    EffectDependency(const EffectDependency&) = delete;
    EffectDependency& operator=(const EffectDependency&) = delete;

    // 기대는 효과의 크기를 모두 다시 센다. 바뀐 값을 적은 뒤에 부른다. 수치를 세는 가운데
    // (ClampCurrent)에는 부르지 못한다. 그때는 효과마다 Error를 남기고 앞의 크기를 지킨다.
    void Notify() noexcept;

private:
    friend class detail::EffectAttachment;

    // 알릴 때 effects에 붙은 effect번 효과의 크기를 다시 세게 한다. effects는 손잡이를 놓을 때까지
    // 살아 있어야 한다. 오류: 할당 실패.
    Result<AbilityWatchHandle> Watch(detail::ActiveEffectList& effects, uint64 effect) noexcept;

    Allocator* allocator_;
    // 처음 기대는 효과가 생길 때 만든다. 알리는 동안에는 함께 쥔다.
    SharedPtr<detail::EffectDependencyState> state_;
};

} // namespace rocks
