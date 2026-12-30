#include "SceneFrameTime.h"

#include <Core/Math/MathUtility.h>
#include <Core/Time/GameClock.h>
#include <World/World.h>

namespace rocks {

SceneFrameTime MakeSceneFrameTime(const World& world) noexcept {
    const GameClock& clock = world.Clock();
    const double unscaledDelta = world.LastStep().unscaledDeltaSeconds;
    SceneFrameTime out;
    out.time = static_cast<float>(clock.GameTimeSeconds());
    out.realTime = static_cast<float>(clock.UnscaledTimeSeconds());
    out.deltaTime =
        static_cast<float>(clock.ClampGameFrameSeconds(unscaledDelta) * clock.TimeScale());
    out.realDeltaTime = static_cast<float>(math::Max(unscaledDelta, 0.0));
    return out;
}

} // namespace rocks
