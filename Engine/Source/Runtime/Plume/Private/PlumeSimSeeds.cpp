#include <Plume/PlumeSimSeeds.h>

#include <Base/NumericLimits.h>
#include <Platform/Fatal.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {

namespace {

// UE FMath::Rand의 음이 아닌 int32 범위다.
constexpr uint32 HostRandomMask = static_cast<uint32>(NumericLimits<int32>::Max());
// 이벤트 run 번호의 표지 bit와 해시 bit다(8.21.5절).
constexpr uint32 EventSpawnRunMark = 0x80000000u;
constexpr uint32 EventHandlerRunMark = 0xC0000000u;
constexpr uint32 EventRunHashMask = 0x3FFFFFFFu;
constexpr uint32 EventSpawnNumberShift = 32;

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

uint32 PlumeParticleEventSpawnRun(uint32 handler, uint32 row) noexcept {
    return EventSpawnRunMark | (PlumeSeedMix(handler, row) & EventRunHashMask);
}

uint32 PlumeParticlePortSpawnRun(uint32 entry) noexcept {
    constexpr uint32 PortSpawnRunMark = 0x40000000u;
    return PortSpawnRunMark | (PlumeSeedMix(PlumePortSpawnRunTag, entry) & EventRunHashMask);
}

uint32 PlumeParticleEventRun(uint32 handler, uint32 row) noexcept {
    return EventHandlerRunMark | (PlumeSeedMix(handler, row) & EventRunHashMask);
}

int32 PlumeEventSpawnNumber(int32 instanceSeed, int32 emitterSeed, uint32 emitterTick,
                            uint32 handler, uint32 row, int32 min, int32 max) noexcept {
    const uint32 tagged = PlumeSeedMix(PlumeEventSpawnNumberTag, PlumeSeedMix(handler, row));
    const uint32 ticked = PlumeSeedMix(emitterTick, tagged);
    const uint32 hash = PlumeSeedMix(static_cast<uint32>(instanceSeed),
                                     PlumeSeedMix(static_cast<uint32>(emitterSeed), ticked));
    // 64bit 곱 축소(% 보다 고르다). 범위는 int32 둘의 차 + 1이라 uint64에 들어간다.
    const uint64 range = static_cast<uint64>(static_cast<int64>(max) - static_cast<int64>(min) + 1);
    const uint64 scaled = (static_cast<uint64>(hash) * range) >> EventSpawnNumberShift;
    return static_cast<int32>(static_cast<int64>(min) + static_cast<int64>(scaled));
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
