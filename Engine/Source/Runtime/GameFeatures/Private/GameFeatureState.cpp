#include <GameFeatures/GameFeatureState.h>

namespace rocks {
namespace {

// enum 순서다. 기술자의 이름(DescriptorGameFeatureStateNames)과 같다.
constexpr StringView GameFeatureStateNames[GameFeatureStateCount] = {"Installed", "Registered",
                                                                     "Loaded", "Active"};

} // namespace

StringView GameFeatureStateName(GameFeatureState state) noexcept {
    const usize index = static_cast<usize>(state);
    return index < GameFeatureStateCount ? GameFeatureStateNames[index] : StringView("Unknown");
}

Optional<GameFeatureState> ParseGameFeatureState(StringView name) noexcept {
    for (usize index = 0; index < GameFeatureStateCount; ++index) {
        if (EqualsIgnoringAsciiCase(name, GameFeatureStateNames[index])) {
            return static_cast<GameFeatureState>(index);
        }
    }

    return {};
}

} // namespace rocks
