#include <Plume/PlumeEngineValue.h>

#include <Base/NumericLimits.h>
#include <Platform/Memory.h>
#include <Plume/PlumeEngineConstants.h>

// 엔진 값 공급 테이블이다(Docs/Design/Plume/08-Simulation/08.16-Pu5bSimulationCore.ko.md 8.16.3절).
namespace rocks {

namespace {

struct EngineValueName {
    StringView name;
    PlumeEngineValue value;
};

// 엔진 상수 테이블 이름마다 공급 종류다(차례는 테이블과 같지만 찾기는 이름으로 한다).
constexpr EngineValueName EngineValueNames[] = {
    {"Engine.WorldDeltaTime", PlumeEngineValue::WorldDeltaTime},
    {"Engine.DeltaTime", PlumeEngineValue::DeltaTime},
    {"Engine.InverseDeltaTime", PlumeEngineValue::InverseDeltaTime},
    {"Engine.Time", PlumeEngineValue::Time},
    {"Engine.RealTime", PlumeEngineValue::RealTime},
    {"Engine.QualityLevel", PlumeEngineValue::QualityLevel},
    {"Engine.Owner.Position", PlumeEngineValue::OwnerPosition},
    {"Engine.Owner.Scale", PlumeEngineValue::OwnerScale},
    {"Engine.Owner.Velocity", PlumeEngineValue::OwnerVelocity},
    {"Engine.Owner.SystemXAxis", PlumeEngineValue::OwnerSystemXAxis},
    {"Engine.Owner.SystemYAxis", PlumeEngineValue::OwnerSystemYAxis},
    {"Engine.Owner.SystemZAxis", PlumeEngineValue::OwnerSystemZAxis},
    {"Engine.Owner.LWCTile", PlumeEngineValue::OwnerLwcTile},
    {"Engine.ExecIndex", PlumeEngineValue::ExecIndex},
    {"Engine.Emitter.ID", PlumeEngineValue::EmitterId},
    {"Engine.Owner.Rotation", PlumeEngineValue::OwnerRotation},
    {"Engine.Owner.SystemLocalToWorld", PlumeEngineValue::OwnerLocalToWorld},
    {"Engine.Owner.SystemWorldToLocal", PlumeEngineValue::OwnerWorldToLocal},
    {"Engine.Owner.SystemLocalToWorldTransposed", PlumeEngineValue::OwnerLocalToWorldTransposed},
    {"Engine.Owner.SystemWorldToLocalTransposed", PlumeEngineValue::OwnerWorldToLocalTransposed},
    {"Engine.Owner.SystemLocalToWorldNoScale", PlumeEngineValue::OwnerLocalToWorldNoScale},
    {"Engine.Owner.SystemWorldToLocalNoScale", PlumeEngineValue::OwnerWorldToLocalNoScale},
    {"Engine.Owner.LODDistance", PlumeEngineValue::OwnerLodDistance},
    {"Engine.Owner.LODDistanceFraction", PlumeEngineValue::OwnerLodDistanceFraction},
    {"Engine.Owner.TimeSinceRendered", PlumeEngineValue::OwnerTimeSinceRendered},
    {"Engine.Owner.ExecutionState", PlumeEngineValue::OwnerExecutionState},
    {"Engine.ExecutionCount", PlumeEngineValue::ExecutionCount},
    {"Engine.Emitter.NumParticles", PlumeEngineValue::EmitterNumParticles},
    {"Engine.Emitter.SimulationPosition", PlumeEngineValue::EmitterSimulationPosition},
    {"Engine.Emitter.TotalSpawnedParticles", PlumeEngineValue::EmitterTotalSpawnedParticles},
    {"Engine.Emitter.SpawnCountScale", PlumeEngineValue::EmitterSpawnCountScale},
    {"Engine.System.NumEmittersAlive", PlumeEngineValue::SystemNumEmittersAlive},
    {"Engine.System.SignificanceIndex", PlumeEngineValue::SystemSignificanceIndex},
    {"Engine.System.RandomSeed", PlumeEngineValue::SystemRandomSeed},
    {"Engine.System.CurrentTimeStep", PlumeEngineValue::SystemCurrentTimeStep},
    {"Engine.System.NumTimeSteps", PlumeEngineValue::SystemNumTimeSteps},
    {"Engine.System.TimeStepFraction", PlumeEngineValue::SystemTimeStepFraction},
    {"Engine.System.NumParticles", PlumeEngineValue::SystemNumParticles},
    {"Engine.System.NumEmitters", PlumeEngineValue::SystemNumEmitters},
    {"Engine.NumSystemInstances", PlumeEngineValue::NumSystemInstances},
    {"Engine.GlobalSpawnCountScale", PlumeEngineValue::GlobalSpawnCountScale},
    {"Engine.GlobalSystemCountScale", PlumeEngineValue::GlobalSystemCountScale},
    {"Engine.System.Age", PlumeEngineValue::SystemAge},
    {"Engine.System.TickCount", PlumeEngineValue::SystemTickCount},
    {"Emitter.Age", PlumeEngineValue::EmitterAge},
    {"Emitter.LocalSpace", PlumeEngineValue::EmitterLocalSpace},
    {"Emitter.Determinism", PlumeEngineValue::EmitterDeterminism},
    {"Emitter.OverrideGlobalSpawnCountScale",
     PlumeEngineValue::EmitterOverrideGlobalSpawnCountScale},
    {"Emitter.RandomSeed", PlumeEngineValue::EmitterRandomSeed},
    {"Engine.Emitter.InstanceSeed", PlumeEngineValue::EmitterInstanceSeed},
    {"Emitter.SpawnGroup", PlumeEngineValue::EmitterSpawnGroup},
    {"Emitter.SpawnInterval", PlumeEngineValue::EmitterSpawnInterval},
    {"Emitter.InterpSpawnStartDt", PlumeEngineValue::EmitterInterpSpawnStartDt},
    {"Engine.SimulationStage.IterationIndex", PlumeEngineValue::SimStageIterationIndex},
    {"Engine.SimulationStage.NumIterations", PlumeEngineValue::SimStageNumIterations},
    {"Engine.SimulationStage.LoopIndex", PlumeEngineValue::SimStageLoopIndex},
    {"Engine.SimulationStage.NumLoops", PlumeEngineValue::SimStageNumLoops},
};

static_assert(sizeof(EngineValueNames) / sizeof(EngineValueNames[0]) == PlumeEngineValueCount);
static_assert(PlumeEngineValueCount == PlumeEngineConstantCount);
static_assert(static_cast<usize>(PlumeEngineValue::SimStageNumLoops) + 1 == PlumeEngineValueCount);

constexpr uint32 Vec3Components = 3;
constexpr uint32 Vec4Components = 4;
constexpr uint32 MatrixRowSize = 4;
constexpr uint32 MatrixComponents = 16;
// VM bool 참은 모든 bit가 1이다(−1).
constexpr uint32 BoolTrueBits = NumericLimits<uint32>::Max();

uint32 FloatBits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

uint32 IntBits(int32 value) noexcept {
    return static_cast<uint32>(value);
}

uint32 BoolBits(bool value) noexcept {
    return value ? BoolTrueBits : 0u;
}

// 스칼라는 성분 0만 값이고 나머지는 0이다.
uint32 ScalarFloat(float value, uint32 component) noexcept {
    return component == 0 ? FloatBits(value) : 0u;
}

uint32 ScalarInt(int32 value, uint32 component) noexcept {
    return component == 0 ? IntBits(value) : 0u;
}

uint32 ScalarBool(bool value, uint32 component) noexcept {
    return component == 0 ? BoolBits(value) : 0u;
}

uint32 Vec3Bits(const Vec3& value, uint32 component) noexcept {
    if (component >= Vec3Components) {
        return 0u;
    }

    const float values[Vec3Components] = {value.x, value.y, value.z};
    return FloatBits(values[component]);
}

uint32 Vec4Bits(const Vec4& value, uint32 component) noexcept {
    if (component >= Vec4Components) {
        return 0u;
    }

    const float values[Vec4Components] = {value.x, value.y, value.z, value.w};
    return FloatBits(values[component]);
}

uint32 QuatBits(const Quat& value, uint32 component) noexcept {
    return Vec4Bits(Vec4(value.x, value.y, value.z, value.w), component);
}

uint32 MatrixBits(const Mat4& value, uint32 component) noexcept {
    return component < MatrixComponents ? FloatBits(value.m[component]) : 0u;
}

// 전치 행렬의 성분이다(행렬 전체를 만들지 않고 원소 하나만 읽는다).
uint32 TransposedMatrixBits(const Mat4& value, uint32 component) noexcept {
    if (component >= MatrixComponents) {
        return 0u;
    }

    const uint32 row = component / MatrixRowSize;
    const uint32 column = component % MatrixRowSize;
    return FloatBits(value.m[column * MatrixRowSize + row]);
}

// 문맥 이미터의 프레임 값이다. 시스템 스크립트(−1)·범위 밖이면 없다.
const PlumeEngineEmitterFrame* ContextEmitter(const PlumeEngineValueContext& context) noexcept {
    if (context.emitter < 0 ||
        static_cast<usize>(context.emitter) >= context.frame->emitters.Size()) {
        return nullptr;
    }

    return &context.frame->emitters[static_cast<usize>(context.emitter)];
}

uint32 EmitterValueBits(PlumeEngineValue value, const PlumeEngineValueContext& context,
                        uint32 component) noexcept {
    const PlumeEngineEmitterFrame* emitter = ContextEmitter(context);
    if (emitter == nullptr) {
        return 0u;
    }

    switch (value) {
    case PlumeEngineValue::EmitterId:
        return ScalarInt(emitter->id, component);
    case PlumeEngineValue::ExecutionCount:
        // 시스템 단계는 0이다(UE는 이미터 문맥에만 묶는다).
        return context.systemStage ? 0u : ScalarInt(emitter->executionCount, component);
    case PlumeEngineValue::EmitterNumParticles:
        return ScalarInt(emitter->numParticles, component);
    case PlumeEngineValue::EmitterTotalSpawnedParticles:
        return ScalarInt(emitter->totalSpawnedParticles, component);
    case PlumeEngineValue::EmitterSpawnCountScale:
        return ScalarFloat(emitter->spawnCountScale, component);
    case PlumeEngineValue::EmitterAge:
        return ScalarFloat(emitter->age, component);
    case PlumeEngineValue::EmitterLocalSpace:
        return ScalarBool(emitter->localSpace, component);
    case PlumeEngineValue::EmitterDeterminism:
        return ScalarBool(emitter->determinism, component);
    case PlumeEngineValue::EmitterOverrideGlobalSpawnCountScale:
        return ScalarBool(false, component);
    case PlumeEngineValue::EmitterRandomSeed:
        return ScalarInt(emitter->randomSeed, component);
    case PlumeEngineValue::EmitterInstanceSeed:
        return ScalarInt(emitter->instanceSeed, component);
    case PlumeEngineValue::EmitterSpawnGroup:
        return ScalarInt(emitter->spawnGroup, component);
    case PlumeEngineValue::EmitterSpawnInterval:
        return ScalarFloat(emitter->spawnInterval, component);
    case PlumeEngineValue::EmitterInterpSpawnStartDt:
        return ScalarFloat(emitter->interpStartDt, component);
    case PlumeEngineValue::SimStageIterationIndex:
    case PlumeEngineValue::SimStageNumIterations:
    case PlumeEngineValue::SimStageLoopIndex:
    case PlumeEngineValue::SimStageNumLoops:
        // 단계 스크립트만 읽고 CPU는 단계를 돌리지 않는다(형식 읽기가 CPU 이미터의 단계를 거부 —
        // 08.32.6절). GPU는 thread 값이 고른다.
        return 0u;
    default:
        return 0u;
    }
}

} // namespace

Result<PlumeEngineValue> PlumeFindEngineValue(StringView constantName) noexcept {
    for (const EngineValueName& entry : EngineValueNames) {
        if (entry.name == constantName) {
            return Result<PlumeEngineValue>::Success(entry.value);
        }
    }

    return Result<PlumeEngineValue>::Failure(ErrorCode::NotFound);
}

uint32 PlumeEngineValueBits(PlumeEngineValue value, const PlumeEngineValueContext& context,
                            uint32 component) noexcept {
    if (context.frame == nullptr) {
        return 0u;
    }

    const PlumeEngineFrame& frame = *context.frame;
    switch (value) {
    case PlumeEngineValue::WorldDeltaTime:
        return ScalarFloat(frame.worldDeltaTime, component);
    case PlumeEngineValue::DeltaTime:
        return ScalarFloat(frame.deltaTime, component);
    case PlumeEngineValue::InverseDeltaTime:
        return ScalarFloat(frame.inverseDeltaTime, component);
    case PlumeEngineValue::Time:
        return ScalarFloat(frame.time, component);
    case PlumeEngineValue::RealTime:
        return ScalarFloat(frame.realTime, component);
    case PlumeEngineValue::QualityLevel:
        return ScalarInt(frame.qualityLevel, component);
    case PlumeEngineValue::OwnerPosition:
    case PlumeEngineValue::EmitterSimulationPosition:
        // 시뮬레이션 위치는 세계 공간 이미터에서만 근원으로 남고 Owner 위치와 같다(8.16.3절).
        return Vec3Bits(frame.ownerPosition, component);
    case PlumeEngineValue::OwnerScale:
        return Vec3Bits(frame.ownerScale, component);
    case PlumeEngineValue::OwnerVelocity:
        return Vec3Bits(frame.ownerVelocity, component);
    case PlumeEngineValue::OwnerSystemXAxis:
        return Vec3Bits(frame.ownerRotation.GetAxisX(), component);
    case PlumeEngineValue::OwnerSystemYAxis:
        return Vec3Bits(frame.ownerRotation.GetAxisY(), component);
    case PlumeEngineValue::OwnerSystemZAxis:
        return Vec3Bits(frame.ownerRotation.GetAxisZ(), component);
    case PlumeEngineValue::OwnerLwcTile:
        return Vec4Bits(frame.ownerLwcTile, component);
    case PlumeEngineValue::ExecIndex:
        // VM 내장(행 번호)이라 공급하지 않는다.
        return 0u;
    case PlumeEngineValue::OwnerRotation:
        return QuatBits(frame.ownerRotation, component);
    case PlumeEngineValue::OwnerLocalToWorld:
        return MatrixBits(frame.ownerLocalToWorld, component);
    case PlumeEngineValue::OwnerWorldToLocal:
        return MatrixBits(frame.ownerWorldToLocal, component);
    case PlumeEngineValue::OwnerLocalToWorldTransposed:
        return TransposedMatrixBits(frame.ownerLocalToWorld, component);
    case PlumeEngineValue::OwnerWorldToLocalTransposed:
        return TransposedMatrixBits(frame.ownerWorldToLocal, component);
    case PlumeEngineValue::OwnerLocalToWorldNoScale:
        return MatrixBits(frame.ownerLocalToWorldNoScale, component);
    case PlumeEngineValue::OwnerWorldToLocalNoScale:
        return MatrixBits(frame.ownerWorldToLocalNoScale, component);
    case PlumeEngineValue::OwnerLodDistance:
        return ScalarFloat(frame.ownerLodDistance, component);
    case PlumeEngineValue::OwnerLodDistanceFraction:
        return ScalarFloat(frame.ownerLodDistanceFraction, component);
    case PlumeEngineValue::OwnerTimeSinceRendered:
        return ScalarFloat(frame.ownerTimeSinceRendered, component);
    case PlumeEngineValue::OwnerExecutionState:
        return ScalarInt(static_cast<int32>(frame.ownerExecutionState), component);
    case PlumeEngineValue::SystemNumEmittersAlive:
        return ScalarInt(frame.systemNumEmittersAlive, component);
    case PlumeEngineValue::SystemSignificanceIndex:
        return ScalarInt(frame.systemSignificanceIndex, component);
    case PlumeEngineValue::SystemRandomSeed:
        return ScalarInt(frame.systemRandomSeed, component);
    case PlumeEngineValue::SystemCurrentTimeStep:
        return ScalarInt(frame.systemCurrentTimeStep, component);
    case PlumeEngineValue::SystemNumTimeSteps:
        return ScalarInt(frame.systemNumTimeSteps, component);
    case PlumeEngineValue::SystemTimeStepFraction:
        return ScalarFloat(frame.systemTimeStepFraction, component);
    case PlumeEngineValue::SystemNumParticles:
        return ScalarInt(frame.systemNumParticles, component);
    case PlumeEngineValue::SystemNumEmitters:
        return ScalarInt(frame.systemNumEmitters, component);
    case PlumeEngineValue::NumSystemInstances:
        // 입자 단계는 0이다(UE는 시스템 문맥에만 묶는다).
        return context.systemStage ? ScalarInt(frame.numSystemInstances, component) : 0u;
    case PlumeEngineValue::GlobalSpawnCountScale:
        return ScalarFloat(frame.globalSpawnCountScale, component);
    case PlumeEngineValue::GlobalSystemCountScale:
        return ScalarFloat(frame.globalSystemCountScale, component);
    case PlumeEngineValue::SystemAge:
        return ScalarFloat(frame.systemAge, component);
    case PlumeEngineValue::SystemTickCount:
        return ScalarInt(frame.systemTickCount, component);
    default:
        return EmitterValueBits(value, context, component);
    }
}

} // namespace rocks
