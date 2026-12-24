#include "CueConditionCheck.h"
#include "QueuedAbilityCue.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <AbilityCues/CueConditionTemplate.h>
#include <Collision/BodyMaterial.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Tags/TagIdSet.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

bool IsLocalPlayerController(World& world, ObjectHandle controller) noexcept {
    const auto local = world.With<Controller>(controller, [](const Controller& found) noexcept {
        return found.IsLocalPlayerController();
    });
    return local && local.Value();
}

// pawn을 조종하는 Controller다. Pawn이 아니면 null이다.
ObjectHandle ControllerOf(World& world, ObjectHandle pawn) noexcept {
    const auto controller =
        world.With<Pawn>(pawn, [](const Pawn& found) noexcept { return found.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

// 이 컴퓨터의 플레이어가 actor를 조종하는지다. actor 자신, Pawn, 그것을 일으킨 Pawn, PlayerState의
// 차례로 찾는다(UE GameplayCueNotifyTypes.cpp FindPlayerControllerFromActor).
bool IsLocallyControlled(World& world, ObjectHandle actor) noexcept {
    if (IsLocalPlayerController(world, actor) ||
        IsLocalPlayerController(world, ControllerOf(world, actor))) {
        return true;
    }

    ObjectHandle instigator;
    ObjectHandle owner;
    (void)world.With<Actor>(actor, [&](const Actor& found) noexcept {
        instigator = found.Instigator();
        owner = found.Owner();
    });
    if (!world.Resolve<Pawn>(actor) &&
        IsLocalPlayerController(world, ControllerOf(world, instigator))) {
        return true;
    }

    return world.Resolve<PlayerState>(actor) && IsLocalPlayerController(world, owner);
}

// 대상의 태그가 requirements에 맞는지다. 컴포넌트가 사라졌으면 태그가 없는 것으로 본다.
bool HasTargetTags(World& world, ObjectHandle component,
                   const tags::ResolvedTagRequirements& requirements) noexcept {
    if (requirements.IsEmpty()) {
        return true;
    }

    const auto matched = world.With<AbilitySystemComponent>(
        component, [&](const AbilitySystemComponent& abilities) noexcept {
            const tags::TagIdSet* const owned = abilities.OwnedTags();
            return owned != nullptr ? Optional<bool>(requirements.Matches(*owned))
                                    : Optional<bool>();
        });
    if (matched && matched.Value().HasValue()) {
        return matched.Value().Value();
    }

    // 빈 집합은 할당하지 않는다.
    SystemAllocator allocator;
    const tags::TagIdSet none(*world.Tags(), allocator);
    return requirements.Matches(none);
}

} // namespace

bool MeetsCueCondition(World& world, const CueConditionTemplate& condition,
                       const QueuedAbilityCue& cue, RandomStream& random) noexcept {
    if (condition.viewer != CueViewer::Everyone) {
        const ObjectHandle viewer = condition.viewerSource == CueViewerSource::Target
                                        ? cue.target
                                        : cue.parameters.instigator;
        if (IsLocallyControlled(world, viewer) !=
            (condition.viewer == CueViewer::LocallyControlled)) {
            return false;
        }
    }

    // 코드가 넣은 값은 범위를 벗어날 수 있다. 모르는 표면으로 본다.
    const uint8 surface = cue.parameters.surfaceType <= MaxPhysicalSurface
                              ? cue.parameters.surfaceType
                              : DefaultPhysicalSurface;
    if (!condition.AllowsSurface(surface) ||
        !HasTargetTags(world, cue.component, condition.targetTags)) {
        return false;
    }

    return condition.chance >= 1.0f || random.NextFloat01() < condition.chance;
}

} // namespace rocks::detail
