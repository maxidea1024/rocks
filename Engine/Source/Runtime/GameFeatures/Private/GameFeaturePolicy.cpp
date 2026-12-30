#include <GameFeatures/GameFeaturePolicy.h>

namespace rocks {

GameFeaturePolicy::~GameFeaturePolicy() = default;

bool GameFeaturePolicy::IsAllowed(StringView, StringBuilderBase&) noexcept {
    return true;
}

GameFeatureState GameFeaturePolicy::InitialState(StringView, GameFeatureState declared) noexcept {
    return declared;
}

Result<void> GameFeaturePolicy::ExtraPreloadAssets(StringView, Array<AssetId>&) noexcept {
    return Result<void>::Success();
}

} // namespace rocks

ROCKS_DEFINE_HOST_SERVICE(rocks::GameFeaturePolicy)
