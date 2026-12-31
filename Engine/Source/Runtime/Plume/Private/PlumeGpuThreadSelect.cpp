#include <Plume/PlumeGpuThreadSelect.h>

#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineValue.h>
#include <Plume/PlumeUniformSourceKind.h>

namespace rocks {

namespace {

// 엔진 값 → thread 값이다(8.27.1절 5항 표·8.32.7절). 아홉 밖이면 false다.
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
    case PlumeEngineValue::SimStageIterationIndex:
        out = PlumeGpuThreadValue::StageIteration;
        return true;
    case PlumeEngineValue::SimStageNumIterations:
        out = PlumeGpuThreadValue::StageNumIterations;
        return true;
    case PlumeEngineValue::SimStageLoopIndex:
        out = PlumeGpuThreadValue::StageLoop;
        return true;
    case PlumeEngineValue::SimStageNumLoops:
        out = PlumeGpuThreadValue::StageNumLoops;
        return true;
    default:
        return false;
    }
}

// 근원 조건(엔진 근원, 이전 값 아님, 그 이미터, 칸 하나)을 지나면 thread 값 후보를 둔다.
bool GpuThreadCandidate(const PlumeUniformSource& source, uint32 slotCount, int32 emitter,
                        PlumeGpuThreadValue& out) noexcept {
    const Span<const PlumeEngineConstant> constants = PlumeEngineConstants();
    if (source.kind != PlumeUniformSourceKind::Engine || source.previous ||
        source.emitter != emitter || slotCount != 1 || source.index < 0 ||
        static_cast<usize>(source.index) >= constants.Size()) {
        return false;
    }

    auto engine = PlumeFindEngineValue(constants[static_cast<usize>(source.index)].name);
    return engine && GpuThreadValueOf(engine.Value(), out);
}

bool GpuThreadIsStageValue(PlumeGpuThreadValue value) noexcept {
    return value >= PlumeGpuThreadValue::StageIteration;
}

} // namespace

bool PlumeSelectGpuThreadValue(const PlumeUniformSource& source, uint32 slotCount, int32 emitter,
                               bool spawn, PlumeGpuThreadValue& out) noexcept {
    PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
    if (!GpuThreadCandidate(source, slotCount, emitter, value) || GpuThreadIsStageValue(value) ||
        (!spawn && value != PlumeGpuThreadValue::ExecutionCount)) {
        return false;
    }

    out = value;
    return true;
}

bool PlumeSelectGpuStageThreadValue(const PlumeUniformSource& source, uint32 slotCount,
                                    int32 emitter, PlumeGpuThreadValue& out) noexcept {
    PlumeGpuThreadValue value = PlumeGpuThreadValue::ExecutionCount;
    if (!GpuThreadCandidate(source, slotCount, emitter, value) ||
        (value != PlumeGpuThreadValue::ExecutionCount && !GpuThreadIsStageValue(value))) {
        return false;
    }

    out = value;
    return true;
}

} // namespace rocks
