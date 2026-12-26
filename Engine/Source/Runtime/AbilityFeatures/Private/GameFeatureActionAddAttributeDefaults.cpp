#include "AddAttributeDefaultsRun.h"

#include <Abilities/CheckAttributeDefaults.h>
#include <AbilityFeatures/GameFeatureActionAddAttributeDefaults.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

Result<UniquePtr<GameFeatureActionRun>>
GameFeatureActionAddAttributeDefaults::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    auto made =
        UniquePtr<detail::AddAttributeDefaultsRun>::TryMake(*init.allocator, *init.allocator);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto prepared = made.Value()->Prepare(init.feature, defaults.View()); !prepared) {
        return MadeRun::Failure(prepared.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void>
GameFeatureActionAddAttributeDefaults::Validate(ObjectRegistry& registry,
                                                StringBuilderBase& problem) const noexcept {
    return CheckAttributeDefaults(registry, defaults.View(), problem);
}

} // namespace rocks
