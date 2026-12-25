#include "AbilityScriptLog.h"
#include "AbilityScriptNotices.h"

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityEvent.h>
#include <Abilities/AbilityFailure.generated.h>
#include <Abilities/AbilityHandle.generated.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityEffectNotice.generated.h>
#include <Object/ObjectRegistry.h>
#include <Tags/Tag.generated.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

using AbilityNotice = Event<const AbilityHandle&, const SoftObjectRef<AbilityDefinition>&>;
using EffectNotice = Event<const AbilityEffectNotice&>;

EventContext NoticeContext(const AbilitySystemComponent& component) noexcept {
    World& world = component.GetWorld();
    return EventContext{world.Objects(), world.Access(), component.Handle()};
}

SoftObjectRef<AbilityDefinition> DefinitionOf(const AbilitySystemComponent& component,
                                              AssetId asset) noexcept {
    SoftObjectRef<AbilityDefinition> made(component.GetWorld().Objects().ObjectAllocator());
    made.asset = asset;
    return made;
}

void SendFailure(AbilitySystemComponent& component, const AbilityEvent& event) noexcept {
    if (!component.abilityFailed.IsBound()) {
        return;
    }

    World& world = component.GetWorld();
    tags::TagSet reasons(world.Objects().ObjectAllocator());
    if (auto reserved = reasons.tags.TryReserve(event.reasons.Size()); !reserved) {
        WarnAbilityScript("AbilitySystemComponent", "AbilityFailed", reserved.Error());
        return;
    }

    // 까닭이 있으면 태그 사전도 있다.
    for (const tags::TagId reason : event.reasons) {
        (void)reasons.tags.TryPushBack(tags::FromTagId(*world.Tags(), reason));
    }

    component.abilityFailed.Broadcast(NoticeContext(component), event.ability,
                                      DefinitionOf(component, event.definition), event.failure,
                                      reasons);
}

EffectNotice& EventOf(AbilitySystemComponent& component, AbilityEffectEventKind kind) noexcept {
    switch (kind) {
    case AbilityEffectEventKind::Applied:
        return component.effectApplied;
    case AbilityEffectEventKind::AppliedToTarget:
        return component.effectAppliedToTarget;
    case AbilityEffectEventKind::Removed:
        return component.effectRemoved;
    case AbilityEffectEventKind::ExecutedOnTarget:
    case AbilityEffectEventKind::Executed:
    case AbilityEffectEventKind::StacksChanged:
    case AbilityEffectEventKind::TimeChanged:
    case AbilityEffectEventKind::DurationEnded:
    case AbilityEffectEventKind::InhibitionChanged:
    case AbilityEffectEventKind::Blocked:
    case AbilityEffectEventKind::Restored:
        break;
    }

    return component.effectUpdated;
}

} // namespace

void AbilityScriptNotices::Send(AbilitySystemComponent& component,
                                const AbilityEvent& event) noexcept {
    const auto send = [&](AbilityNotice& notice) noexcept {
        if (notice.IsBound()) {
            notice.Broadcast(NoticeContext(component), event.ability,
                             DefinitionOf(component, event.definition));
        }
    };
    switch (event.kind) {
    case AbilityEventKind::Granted:
        send(component.abilityGranted);
        return;
    case AbilityEventKind::Removed:
        send(component.abilityRemoved);
        return;
    case AbilityEventKind::Activated:
        send(component.abilityActivated);
        return;
    case AbilityEventKind::Committed:
        send(component.abilityCommitted);
        return;
    case AbilityEventKind::Failed:
        SendFailure(component, event);
        return;
    case AbilityEventKind::Ended:
        if (component.abilityEnded.IsBound()) {
            component.abilityEnded.Broadcast(NoticeContext(component), event.ability,
                                             DefinitionOf(component, event.definition),
                                             event.cancelled);
        }

        return;
    }
}

void AbilityScriptNotices::Send(AbilitySystemComponent& component,
                                const AbilityEffectEvent& event) noexcept {
    EffectNotice& target = EventOf(component, event.kind);
    if (!target.IsBound()) {
        return;
    }

    target.Broadcast(NoticeContext(component), Make(component.GetWorld(), event));
}

AbilityEffectNotice AbilityScriptNotices::Make(World& world,
                                               const AbilityEffectEvent& event) noexcept {
    AbilityEffectNotice notice(world.Objects().ObjectAllocator());
    notice.kind = event.kind;
    notice.effect = event.effect;
    notice.effectAsset.asset = event.data.asset;
    notice.target = WeakObjectRef<AbilitySystemComponent>(event.target);
    notice.instigator = WeakObjectRef<Actor>(event.context.instigator);
    notice.causer = WeakObjectRef<Actor>(event.context.causer);
    notice.level = event.level;
    notice.oldStacks = event.oldStacks;
    notice.stacks = event.stacks;
    notice.inhibited = event.inhibited;
    notice.removal = event.removal;
    return notice;
}

AbilityUse AbilityScriptNotices::Make(World& world, const AbilityEvent& event) noexcept {
    AbilityUse use(world.Objects().ObjectAllocator());
    use.ability = event.ability;
    use.definition.asset = event.definition;
    use.cancelled = event.cancelled;
    return use;
}

AbilityEffectNotice AbilityScriptNotices::Copy(World& world,
                                               const AbilityEffectNotice& notice) noexcept {
    AbilityEffectNotice copy(world.Objects().ObjectAllocator());
    copy.kind = notice.kind;
    copy.effect = notice.effect;
    copy.effectAsset.asset = notice.effectAsset.asset;
    copy.target = notice.target;
    copy.instigator = notice.instigator;
    copy.causer = notice.causer;
    copy.level = notice.level;
    copy.oldStacks = notice.oldStacks;
    copy.stacks = notice.stacks;
    copy.inhibited = notice.inhibited;
    copy.removal = notice.removal;
    return copy;
}

AbilityUse AbilityScriptNotices::Copy(World& world, const AbilityUse& use) noexcept {
    AbilityUse copy(world.Objects().ObjectAllocator());
    copy.ability = use.ability;
    copy.definition.asset = use.definition.asset;
    copy.cancelled = use.cancelled;
    return copy;
}

} // namespace rocks::detail
