#include "TestFeatureRun.h"

#include <Core/Text/StringBuilder.h>
#include <GameFeaturesTestFixtures/TestFeatureAction.h>

namespace rocks::game_feature_fixture {

Result<UniquePtr<GameFeatureActionRun>>
TestFeatureAction::CreateRun(const GameFeatureActionInit& init) const noexcept {
    using MadeRun = Result<UniquePtr<GameFeatureActionRun>>;
    if (createNothing) {
        return MadeRun::Success(UniquePtr<GameFeatureActionRun>());
    }

    if (auto noted = NotifyTestFeatureProbe(TestFeatureHook::Create, init.feature, label.View());
        !noted) {
        return MadeRun::Failure(noted.Error());
    }

    auto made = UniquePtr<TestFeatureRun>::TryMake(*init.allocator, *init.allocator);
    if (!made) {
        return MadeRun::Failure(made.Error());
    }

    if (auto named = made.Value()->Name(init.feature, label.View()); !named) {
        return MadeRun::Failure(named.Error());
    }

    return MadeRun::Success(UniquePtr<GameFeatureActionRun>(Move(made.Value())));
}

Result<void> TestFeatureAction::Validate(ObjectRegistry&, StringBuilderBase& out) const noexcept {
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
