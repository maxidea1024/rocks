#include "GameFeatureSettings.h"
#include "GameFeatureCommands.h"

#include <Config/ConfigContext.h>

namespace rocks::detail {
namespace {

// 끄기를 붙잡은 채 이만큼 지나면 알린다(Docs/Design/ModularGameplay 5.5절 — 10초).
constexpr int64 DefaultHoldWarningMilliseconds = 10000;
// 하루다. 실수로 넣은 큰 값을 막는다.
constexpr int64 MaxHoldWarningMilliseconds = 24ll * 60 * 60 * 1000;

} // namespace

constinit BootCVar<String> GameFeaturesVar =
    cvar::Boot("game.features", "")
        .Help("Startup state of game features, for example Fishing:Active,Racing:Installed. "
              "Overrides the plugin descriptors. Fixed after startup.");

constinit CVar<int64> GameFeatureHoldWarningVar =
    cvar::Var("game.feature_hold_warning_ms", DefaultHoldWarningMilliseconds)
        .Help("Warn when an action keeps a game feature from turning off for this long "
              "(milliseconds; 0 never warns).")
        .Range(0, MaxHoldWarningMilliseconds);

bool GameFeatureOverrideReader::Next() noexcept {
    while (valid_ && !rest_.IsEmpty()) {
        StringView entry = rest_;
        // 쉼표가 없으면 둘 다 그대로다(남은 것 전체가 마지막 항목이다).
        StringView after;
        (void)rest_.Split(",", entry, after);
        rest_ = after;
        entry_ = entry.TrimAscii();
        if (entry_.IsEmpty()) {
            continue;
        }

        StringView feature;
        StringView state;
        if (!entry_.Split(":", feature, state)) {
            valid_ = false;
            return false;
        }

        feature_ = feature.TrimAscii();
        const Optional<GameFeatureState> parsed = ParseGameFeatureState(state.TrimAscii());
        valid_ = !feature_.IsEmpty() && parsed.HasValue();
        if (valid_) {
            state_ = parsed.Value();
        }

        return valid_;
    }

    return false;
}

Result<void> RegisterGameFeatureSettings(config::ConfigContext& context) noexcept {
    if (auto registered = context.Register(GameFeaturesVar, GameFeatureHoldWarningVar);
        !registered) {
        return registered;
    }

    return RegisterGameFeatureCommands(context);
}

} // namespace rocks::detail
