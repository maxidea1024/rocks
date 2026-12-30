#include <Platform/Fatal.h>
#include <StateTree/StateTreeRandomDuration.h>

namespace rocks {

namespace {

uint16 StateTreeDurationUnits(float seconds) noexcept {
    if (!StateTreeRandomDuration::CanHold(seconds)) {
        platform::Fatal("StateTreeRandomDuration seconds are out of range");
    }

    return static_cast<uint16>(seconds * StateTreeRandomDuration::UnitsPerSecond + 0.5f);
}

} // namespace

void StateTreeRandomDuration::Set(float durationSeconds, float varianceSeconds) noexcept {
    duration = StateTreeDurationUnits(durationSeconds);
    variance = StateTreeDurationUnits(varianceSeconds);
}

float StateTreeRandomDuration::Draw(RandomStream& random) const noexcept {
    const int32 center = duration;
    const int32 spread = variance;
    const int32 minimum = center > spread ? center - spread : 0;
    return static_cast<float>(random.NextInt32InRange(minimum, center + spread)) / UnitsPerSecond;
}

} // namespace rocks
