#pragma once

#include <Abilities/AbilityTemplateLease.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>

namespace rocks {

namespace detail {
class AbilityScriptWatches;
class AbilitySystemState;
} // namespace detail

// 미리 읽은 효과를 쥐는 Sparks 객체다(Docs/Design/Abilities 9.4절). AbilitySystemComponent의
// Preload가 준다. Release를 부르거나 컴포넌트가 World를 떠날 때까지 살고, 같은 효과면 같은 객체다.
// C++는 AbilityTemplateLease를 쓴다.
//
// 사용 예(Sparks — 무기를 들 때 그 무기의 효과를 읽어 둔다):
//   Burn = System?.Preload(weapon.BurnEffect);
//   if (!(Burn?.IsFinished() ?? true)) { await Burn?.Finished; }
//   if (Burn?.IsReady() ?? false) { _ = System?.ApplyEffect(weapon.BurnEffect, 1.0); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityPreload final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityPreload(Allocator& allocator) noexcept;
    ~AbilityPreload() noexcept;

    // 읽기가 끝났다. 실패한 것도 끝난 것이다. 읽을 때마다 한 번 온다. 받을 때 이미 끝나 있었으면
    // 오지 않는다. 실패한 효과를 Preload에 또 넘기면 같은 객체로 다시 읽는다.
    ROCKS_PROPERTY(ScriptAssignable) Event<> finished;

    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsFinished() const noexcept {
        return lease_.IsFinished();
    }

    // 효과를 바로 적용할 수 있는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsReady() const noexcept {
        return lease_.IsReady();
    }

    // 읽어 둔 것을 놓는다. 그 뒤로 이 객체는 비었고 finished도 오지 않는다. 이미 놓았으면 아무 일도
    // 없다.
    ROCKS_FUNCTION(ScriptCallable) void Release() noexcept;

private:
    friend class detail::AbilityScriptWatches;

    ROCKS_NATIVE() WeakPtr<detail::AbilitySystemState> state_;
    ROCKS_NATIVE() AbilityTemplateLease lease_;
};

} // namespace rocks
