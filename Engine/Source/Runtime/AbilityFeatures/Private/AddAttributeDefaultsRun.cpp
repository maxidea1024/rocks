#include "AbilityFeaturesLog.h"
#include "AddAttributeDefaultsRun.h"

#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AddAttributeDefaultsRun::Prepare(StringView feature,
                                              Span<const AttributeSetEntry> entries) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    for (const AttributeSetEntry& entry : entries) {
        auto copy = entries_.TryEmplaceBack(allocator_);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        entries_.Last().set = entry.set;
        if (auto copied = entries_.Last().initial.TryAppend(entry.initial.View()); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> AddAttributeDefaultsRun::OnWorldAdded(GameFeatureInstance&, World& world) noexcept {
    // 클라이언트도 수치 묶음을 스스로 만든다. 그래서 모든 World에 등록한다.
    auto* const abilities = world.GetSubsystem<AbilityWorldSubsystem>();
    if (abilities == nullptr) {
        Log::Warning(LogAbilityFeatures,
                     "{Feature}: World {World} has no ability subsystem, so the attribute defaults "
                     "of the feature change nothing there",
                     feature_.View(), world.Name());
        return Result<void>::Success();
    }

    auto handle = abilities->AddAttributeDefaults(entries_.View());
    if (!handle) {
        Log::Error(LogAbilityFeatures,
                   "{Feature}: the attribute defaults could not be added to World {World} "
                   "({Error})",
                   feature_.View(), world.Name(), ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    return added_.TryPushBack(Added{&world, Move(handle.Value())});
}

void AddAttributeDefaultsRun::OnWorldRemoved(GameFeatureInstance&, World& world) noexcept {
    for (usize index = added_.Size(); index-- > 0;) {
        if (added_[index].world == &world) {
            (void)added_.TryRemoveAt(index);
        }
    }
}

} // namespace rocks::detail
