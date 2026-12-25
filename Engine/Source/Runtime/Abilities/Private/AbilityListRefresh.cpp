#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AbilityTemplateStore.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

// 받은 능력을 다시 저장한 에셋의 새 사본으로 바꾸는 일이다(Docs/Design/Abilities 3.7절).
namespace rocks::detail {

namespace {

template <class T>
void Trade(T& left, T& right) noexcept {
    T held(Move(left));
    left = Move(right);
    right = Move(held);
}

} // namespace

// 받은 능력에서 사본이 바뀌면 함께 바뀌는 것이다.
struct AbilityList::GrantVersion {
    GrantVersion(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : tags(dictionary, allocator), links(allocator) {
    }

    // grant의 것과 맞바꾼다.
    void Exchange(AbilityGrant& grant) noexcept {
        Trade(templates, grant.templates);
        Trade(definition, grant.definition);
        Trade(tags, grant.tags);
        Trade(type, grant.type);
        Trade(links, grant.links);
    }

    SharedPtr<const AbilityTemplateSet> templates{};
    uint32 definition = AbilityTemplateSet::Root;
    tags::TagIdSet tags;
    TypeLease type{};
    Array<PropertyBagObjectLink> links;
};

void AbilityList::FollowTemplates() noexcept {
    if (closed_) {
        return;
    }

    // 풀리면서 돌지 않는 것을 바꾼다. 나머지는 끝날 때 바꾼다.
    const Lock lock(*this);
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        if (grant->prepared && FindNextTemplates(*grant)) {
            hasEnded_ = true;
        }
    }
}

bool AbilityList::FindNextTemplates(AbilityGrant& grant) const noexcept {
    grant.nextTemplates.Reset();
    SharedPtr<const AbilityTemplateSet> newest = world_->templates != nullptr
                                                     ? world_->templates->NewestOf(*grant.templates)
                                                     : SharedPtr<const AbilityTemplateSet>{};
    if (!newest) {
        return false;
    }

    const Span<const AbilityDefinitionTemplate> abilities = newest->Abilities();
    for (usize index = 0; index < abilities.Size(); ++index) {
        if (abilities[index].asset == grant.asset) {
            grant.nextTemplates = Move(newest);
            grant.nextDefinition = static_cast<uint32>(index);
            return true;
        }
    }

    // 목록에서 뺐다. 받은 것을 거두는 일은 준 쪽의 몫이다.
    return false;
}

bool AbilityList::CanRenew(const AbilityGrant& grant) noexcept {
    // 끝난 뒤에도 그 객체의 스크립트가 아직 돌고 있을 수 있다.
    return grant.nextTemplates && grant.prepared && !grant.IsActive() &&
           grant.primary->calls == 0 && !grant.primary->waitsForScripts;
}

Result<SharedPtr<AbilityInstance>> AbilityList::MakeNext(AbilityGrant& grant,
                                                         GrantVersion& version) noexcept {
    using Made = Result<SharedPtr<AbilityInstance>>;
    if (auto copied = version.tags.TryCopyFrom(grant.dynamicTags); !copied) {
        return Made::Failure(copied.Error());
    }

    // 앞의 객체가 OnRemoved를 받을 때까지 grant는 옛 사본을 쓴다.
    version.Exchange(grant);
    const auto resolved = ResolveClass(grant);
    auto made = resolved ? MakeInstance(grant) : Made::Failure(resolved.Error());
    version.Exchange(grant);
    return made;
}

void AbilityList::Renew(const SharedPtr<AbilityGrant>& grant) noexcept {
    const auto fail = [&](ErrorCode error) noexcept {
        const AbilitySystemComponent& component = owner_.Component();
        Log::Error(LogAbilities,
                   "The ability system of actor {Owner} can't use the new version of Ability "
                   "{Asset}: {Error}. The previous version stays in use",
                   component.GetWorld().GetEntityId(component.GetOwner()), grant->asset,
                   ErrorCodeName(error));
    };
    if (grant->primary->isScript) {
        // PerExecution의 객체가 끝낸 스크립트가 아직 돌고 있을 수 있다. 돌아오면 다시 온다.
        if (auto waiting = WaitForScripts(grant->primary); !waiting) {
            grant->nextTemplates.Reset();
            fail(waiting.Error());
            return;
        }

        if (grant->primary->waitsForScripts) {
            return;
        }
    }

    GrantVersion version(blocks_.Value().Dictionary(), *allocator_);
    version.templates = Move(grant->nextTemplates);
    version.definition = grant->nextDefinition;
    grant->nextTemplates.Reset();
    auto made = MakeNext(*grant, version);
    if (grant->gone) {
        // 객체를 만드는 가운데 컴포넌트가 World를 떠났다.
        if (made) {
            ReleaseInstance(*made.Value());
        }

        return;
    }

    if (!made) {
        fail(made.Error());
        return;
    }

    // 아래에서 컴포넌트가 World를 떠나면 Retire가 두 객체를 모두 놓는다.
    grant->nextPrimary = Move(made.Value());
    grant->prepared = false;
    grant->granted = false;
    {
        const Using use(grant->primary);
        (void)Call(*grant->primary, [](Ability& ability) noexcept { ability.OnRemoved(); });
    }

    if (grant->gone) {
        return;
    }

    ReleaseInstance(*grant->primary);
    version.Exchange(*grant);
    grant->primary = Move(grant->nextPrimary);
    grant->nextPrimary.Reset();
    grant->prepared = true;
    grant->startFailed = false;
    if (TellGranted(grant)) {
        // 받은 능력의 목록은 그대로라 Removed와 Granted를 알리지 않는다.
        grant->granted = true;
        StartSelf(grant);
    }
}

} // namespace rocks::detail
