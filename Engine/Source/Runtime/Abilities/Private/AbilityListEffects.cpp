#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AttachedAbilities.h"
#include "EffectSpecState.h"

#include <Abilities/AbilitiesLog.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

// 효과가 능력을 주고 거두고 막는 일이다(Docs/Design/Abilities 5.9절).
namespace rocks::detail {

bool AbilityList::KeepGiven(uint64 serial) noexcept {
    const SharedPtr<AbilityGrant> grant = FindShared(serial, true);
    if (!grant || grant->leaving > AbilityGrant::Leaving::TakenByEffect) {
        return false;
    }

    for (const Change& change : changes_) {
        if (change.kind == Change::Kind::Remove && change.grant.Get() == grant.Get()) {
            return false;
        }
    }

    grant->leaving = AbilityGrant::Leaving::No;
    return true;
}

void AbilityList::GiveFrom(const EffectSpecState& spec, uint64 effect,
                           AttachedAbilities& abilities) noexcept {
    // 닫혔으면 컴포넌트가 떠나는 가운데다. 규칙을 정하지 않는 쪽은 정하는 쪽이 준 것을 받는다.
    if (closed_ || !HasAuthority()) {
        return;
    }

    // 모두 넣고 번호를 적은 뒤에 준비한다. 준비하며 부른 게임 코드가 효과를 떼면 TakeFrom이 적은
    // 번호를 모두 거둔다.
    const Lock lock(*this);
    const Array<EffectAbilityGrantTemplate>& grants = abilities.Grants();
    for (usize index = 0; index < grants.Size(); ++index) {
        uint64& serial = abilities.serials[index];
        if (serial != 0 && KeepGiven(serial)) {
            continue;
        }

        serial = 0;
        const AbilityDefinitionTemplate& data = abilities.templates->Ability(grants[index].ability);
        const float level = grants[index].level.At(spec.level);
        if (!math::IsFinite(level)) {
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) does not give Ability ({Ability}): its level is "
                       "not finite",
                       spec.Effect().name, data.name);
            continue;
        }

        const auto given = [&]() noexcept -> Result<uint64> {
            auto made = MakeGrant(
                data.asset, level,
                {.sourceObject = spec.context.sourceObject, .inputTag = grants[index].inputTag});
            if (!made) {
                return Result<uint64>::Failure(made.Error());
            }

            AbilityGrant& grant = *made.Value();
            grant.templates = abilities.templates;
            grant.definition = grants[index].ability;
            grant.effectSerial = effect;
            if (auto copied = grant.callerValues.TryAppend(spec.CallerValues()); !copied) {
                return Result<uint64>::Failure(copied.Error());
            }

            return QueueGrant(Move(made.Value()));
        }();
        if (given) {
            serial = given.Value();
        } else {
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) does not give Ability ({Ability}): {Error}",
                       spec.Effect().name, data.name, ErrorCodeName(given.Error()));
        }
    }
}

void AbilityList::TakeFrom(AttachedAbilities& abilities) noexcept {
    const Lock lock(*this);
    const Array<EffectAbilityGrantTemplate>& grants = abilities.Grants();
    for (usize index = 0; index < grants.Size(); ++index) {
        uint64& serial = abilities.serials[index];
        const EffectAbilityRemoval removal = grants[index].removal;
        if (serial == 0 || removal == EffectAbilityRemoval::Keep) {
            continue;
        }

        // 표시만 하므로 할당하지 않는다. 가장 바깥의 잠금이 풀릴 때 뺀다.
        const bool cancels = removal == EffectAbilityRemoval::Cancel;
        const SharedPtr<AbilityGrant> grant = FindShared(serial, true);
        if (grant) {
            grant->Leave(cancels ? AbilityGrant::Leaving::Now
                                 : AbilityGrant::Leaving::TakenByEffect);
            hasEnded_ = true;
        }

        if (cancels || !grant) {
            serial = 0;
        }
    }
}

} // namespace rocks::detail
