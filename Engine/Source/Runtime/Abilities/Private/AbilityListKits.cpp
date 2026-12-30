#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>

// AbilityKit이 능력을 주고 거두는 일이다(Docs/Design/Abilities 11.2.1절).
namespace rocks::detail {

void AbilityList::GiveKit(const SharedPtr<const AbilityTemplateSet>& templates,
                          ObjectHandle sourceObject, Array<uint64>& serials) noexcept {
    // 모두 넣고 번호를 적은 뒤에 준비한다. 준비하며 부른 게임 코드가 AbilityKit을 빼도 준 것을 다
    // 안다.
    const Lock lock(*this);
    const AbilityKitTemplate& kit = *templates->Kit();
    for (usize index = 0; index < kit.abilities.Size(); ++index) {
        const AbilityKitTemplate::Ability& entry = kit.abilities[index];
        const AbilityDefinitionTemplate& data = templates->Ability(entry.ability);
        const auto given = [&]() noexcept -> Result<uint64> {
            auto made = MakeGrant(data.asset, entry.level,
                                  {.sourceObject = sourceObject, .inputTag = entry.inputTag});
            if (!made) {
                return Result<uint64>::Failure(made.Error());
            }

            made.Value()->templates = templates;
            made.Value()->definition = entry.ability;
            return QueueGrant(Move(made.Value()));
        }();
        if (given) {
            serials[index] = given.Value();
        } else {
            Log::Error(LogAbilities,
                       "Ability Kit ({Asset}) does not give Ability ({Ability}): "
                       "{Error}",
                       kit.name, data.name, ErrorCodeName(given.Error()));
        }
    }
}

void AbilityList::TakeKit(const Array<uint64>& serials, AbilityRemoval how) noexcept {
    const Lock lock(*this);
    for (const uint64 serial : serials) {
        // 표시만 하므로 할당하지 않는다. 가장 바깥의 잠금이 풀릴 때 뺀다.
        if (const SharedPtr<AbilityGrant> grant =
                serial != 0 ? FindShared(serial, true) : SharedPtr<AbilityGrant>{}) {
            grant->Leave(how == AbilityRemoval::Cancel ? AbilityGrant::Leaving::Now
                                                       : AbilityGrant::Leaving::WhenEnded);
            hasEnded_ = true;
        }
    }
}

} // namespace rocks::detail
