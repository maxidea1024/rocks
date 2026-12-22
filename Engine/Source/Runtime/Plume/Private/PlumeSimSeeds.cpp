#include <Plume/PlumeSimSeeds.h>

#include <Base/NumericLimits.h>
#include <Platform/Fatal.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {

namespace {

// UE FMath::Rand의 음이 아닌 int32 범위다.
constexpr uint32 HostRandomMask = static_cast<uint32>(NumericLimits<int32>::Max());

} // namespace

int32 PlumeHostRandom(RandomStream& stream) noexcept {
    return static_cast<int32>(stream.NextUInt32() & HostRandomMask);
}

uint32 PlumeSeedMix(uint32 a, uint32 b) noexcept {
    return PlumeVmHash(a ^ PlumeVmHash(b));
}

int32 PlumeSeedWithOffset(int32 seed, int32 offset) noexcept {
    return static_cast<int32>(static_cast<uint32>(seed) + static_cast<uint32>(offset));
}

uint32 PlumeSystemRunSeed(uint32 batchTick, uint32 run) noexcept {
    return PlumeSeedMix(batchTick, run);
}

uint32 PlumeParticleSpawnRun(uint32 spawnInfoIndex) noexcept {
    return spawnInfoIndex + 1u;
}

uint32 PlumeParticleRunSeed(int32 instanceSeed, int32 emitterSeed, uint32 emitterTick,
                            uint32 run) noexcept {
    const uint32 tickRun = PlumeSeedMix(emitterTick, run);
    const uint32 emitterMix = PlumeSeedMix(static_cast<uint32>(emitterSeed), tickRun);
    return PlumeSeedMix(static_cast<uint32>(instanceSeed), emitterMix);
}

int32 PlumeDrawInstanceSeeds(const PlumeSystemSimSettings& settings, RandomStream& stream,
                             Span<int32> emitterInstanceSeeds, bool hasActiveEmitters) noexcept {
    if (emitterInstanceSeeds.Size() != settings.emitters.Size()) {
        platform::Fatal("Plume instance seed span differs from the emitter count");
    }

    for (int32& seed : emitterInstanceSeeds) {
        seed = PlumeHostRandom(stream);
    }

    return settings.determinism || !hasActiveEmitters ? settings.randomSeed
                                                      : PlumeHostRandom(stream);
}

} // namespace rocks
