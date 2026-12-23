#include <GameFeatures/GameFeatureAction.h>

namespace rocks {

Result<void> GameFeatureAction::Validate(StringBuilderBase& problem) const noexcept {
    (void)problem;
    return Result<void>::Success();
}

} // namespace rocks
