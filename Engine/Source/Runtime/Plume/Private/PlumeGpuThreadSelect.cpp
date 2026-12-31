#include <Plume/PlumeGpuThreadSelect.h>

#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeUniformSourceKind.h>

namespace rocks {

namespace {

// 엔진 값 → thread 값이다(8.27.1절 5항 표). 다섯 밖이면 false다.
bool GpuThreadValueOf(PlumeEngineValue engine, PlumeGpuThreadValue& out) noexcept {
    switch (engine) {
    case PlumeEngineValue::ExecutionCount:
        out = PlumeGpuThreadValue::ExecutionCount;
        return true;
    case PlumeEngineValue::EmitterSpawnInterval:
        out = PlumeGpuThreadValue::SpawnInterval;
        return true;
    case PlumeEngineValue::EmitterInterpSpawnStartDt:
        out = PlumeGpuThreadValue::InterpStartDt;
        return true;
    case PlumeEngineValue::EmitterSpawnGroup:
        out = PlumeGpuThreadValue::SpawnGroup;
        return true;
    case PlumeEngineValue::EmitterTotalSpawnedParticles:
        out = PlumeGpuThreadValue::TotalSpawnedParticles;
        return true;
    default:
        return false;
    }
}

} // namespace

bool PlumeSelectGpuThreadValue(const PlumeUniformSource& source, uint32 slotCount, int32 emitter,
                               bool spawn, PlumeGpuThreadValue& out) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    if (source.kind != PlumeUniformSourceKind::Engine || source.previous ||
        source.emitter != emitter || slotCount != 1 || source.index < 0 ||
        static_cast<usize>(source.index) >= constants.Size()) {
        return false;
    }

    auto engine = PlumeFindEngineValue(constants[static_cast<usize>(source.index)].name);
    PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
    if (!engine || !GpuThreadValueOf(engine.Value(), value) ||
        (!spawn && value != PlumeGpuThreadValue::ExecutionCount)) {
        return false;
    }

    out = value;
    return true;
}

} // namespace rocks
