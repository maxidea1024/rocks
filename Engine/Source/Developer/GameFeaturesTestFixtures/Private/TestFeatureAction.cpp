#include <Core/Text/StringBuilder.h>
#include <GameFeaturesTestFixtures/TestFeatureAction.h>

namespace rocks::game_feature_fixture {

Result<UniquePtr<GameFeatureActionRun>>
TestFeatureAction::CreateRun(const GameFeatureActionInit& init) const noexcept {
    return UniquePtr<GameFeatureActionRun>::TryMake(*init.allocator);
}

Result<void> TestFeatureAction::Validate(StringBuilderBase& out) const noexcept {
    if (failSilently) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (problem.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto written = out.TryAppend(problem.View()); !written) {
        return written;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::game_feature_fixture
