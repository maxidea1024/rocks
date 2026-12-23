#include "GameFeatureTestScene.h"

#include <GameFeatures/GameFeaturesModule.h>
#include <GameFeaturesTestFixtures/GameFeaturesTestFixtures.module.generated.h>
#include <InputActions/InputActionsModule.h>

namespace rocks::game_feature_test {

FeatureScene::FeatureScene() noexcept {
    if (!env.Ready() || !input::RegisterInputActionsTypes(env.modules) ||
        !RegisterGameFeaturesTypes(env.modules) ||
        !generated::GameFeaturesTestFixtures::RegisterModuleTypes(env.modules)) {
        return;
    }

    ObjectRegistry& registry = *env.source;
    auto made = NewPackage(registry, registry.OwnerAccess(), asset_test::FixedId(FeaturePackageId),
                           PackageKind::Editor);
    if (!made) {
        return;
    }

    package = Move(made.Value());
    data = asset_test::Make<GameFeatureData>(registry, TypeIdOf<GameFeatureData>(),
                                             package.Handle(), "");
    ready = !data.IsNull();
}

} // namespace rocks::game_feature_test
