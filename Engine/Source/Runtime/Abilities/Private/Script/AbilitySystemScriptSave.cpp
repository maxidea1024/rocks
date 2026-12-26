// 스크립트가 부르는 저장과 복구다(Docs/Design/Abilities 10.3절).
#include "../AbilitySystemState.h"
#include "AbilityRestoreBoard.h"
#include "AbilityStateText.h"
#include "AbilitySystemScript.h"
#include "FindAbilityWorldSystem.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityWorldSystem.generated.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <World/World.h>

namespace rocks {

namespace {

using Restoring = Result<WeakObjectRef<AbilityRestore>>;

} // namespace

AbilityStateData AbilitySystemComponent::ScriptSaveState() const noexcept {
    AbilityStateData made(*allocator_);
    const auto state = SaveState();
    const auto written = state
                             ? detail::AbilityStateText::Write(GetWorld(), state.Value(), made.data)
                             : Result<void>::Failure(state.Error());
    (void)detail::AbilitySystemScript::Call("SaveState").Check(written);
    return made;
}

WeakObjectRef<AbilityRestore>
AbilitySystemComponent::ScriptRestoreState(const AbilityStateData& state) noexcept {
    const auto start = [&]() noexcept -> Restoring {
        if (!state_) {
            return Restoring::Failure(ErrorCode::NotReady);
        }

        World& world = GetWorld();
        SharedPtr<detail::AbilityRestoreBoard> board;
        (void)world.With<AbilityWorldSystem>(
            detail::FindAbilityWorldSystem(world),
            [&](AbilityWorldSystem& system) noexcept { board = system.RestoreBoard(); });
        return board ? board->Start(*this, state.data.View())
                     : Restoring::Failure(ErrorCode::NotReady);
    };
    return detail::AbilitySystemScript::Call("RestoreState").Object(start());
}

} // namespace rocks
