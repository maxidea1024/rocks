#include "AbilityCueSettings.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks {

namespace {

constexpr double DefaultCueMaxDelayMilliseconds = 500.0;
constexpr double LongestCueMaxDelayMilliseconds = 60000.0;

constinit CVar<double> CueMaxDelayVar =
    cvar::Var("game.abilities.cue_max_delay_ms", DefaultCueMaxDelayMilliseconds)
        .Help("How long a one-shot ability cue may wait for its assets before it is dropped "
              "(milliseconds of game time). Cues that stay on wait until they are removed.")
        .Range(0.0, LongestCueMaxDelayMilliseconds);

} // namespace

Result<void> RegisterAbilityCueSettings(config::ConfigContext& context) noexcept {
    return context.Register(CueMaxDelayVar);
}

double AbilityCueMaxDelayMilliseconds() noexcept {
    return CueMaxDelayVar.GetOrDefault();
}

} // namespace rocks
