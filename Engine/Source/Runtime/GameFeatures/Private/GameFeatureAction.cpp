#include <GameFeatures/GameFeatureAction.h>

namespace rocks {

Result<void> GameFeatureAction::Validate(ObjectRegistry& registry,
                                         StringBuilderBase& problem) const noexcept {
    (void)registry;
    (void)problem;
    return Result<void>::Success();
}

} // namespace rocks
