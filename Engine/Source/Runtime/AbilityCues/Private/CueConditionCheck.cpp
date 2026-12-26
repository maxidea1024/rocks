#include "CueConditionCheck.h"
#include "FindLocalPlayer.h"
#include "QueuedAbilityCue.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <AbilityCues/CueConditionTemplate.h>
#include <Collision/BodyMaterial.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Tags/TagIdSet.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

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
        const bool isLocal = !FindLocalPlayer(world, viewer).IsNull();
        if (isLocal != (condition.viewer == CueViewer::LocallyControlled)) {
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
