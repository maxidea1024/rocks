#include <GameFeaturesTestFixtures/TestEditorFeatureAction.h>

namespace rocks::game_feature_fixture {

Result<UniquePtr<GameFeatureActionRun>>
TestEditorFeatureAction::CreateRun(const GameFeatureActionInit& init) const noexcept {
    return UniquePtr<GameFeatureActionRun>::TryMake(*init.allocator);
}

} // namespace rocks::game_feature_fixture
