#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeTypeRegistry.h>

// 엔진 상수 표와 엔진 타입이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절).
namespace rocks {

namespace {

// UE FNiagaraConstants::Init SystemParameters 순서다.
constexpr PlumeEngineConstant EngineConstantTable[] = {
    {"Engine.WorldDeltaTime", "float"},
    {"Engine.DeltaTime", "float"},
    {"Engine.InverseDeltaTime", "float"},
    {"Engine.Time", "float"},
    {"Engine.RealTime", "float"},
    {"Engine.QualityLevel", "int"},
    {"Engine.Owner.Position", "position"},
    {"Engine.Owner.Scale", "vec3"},
    {"Engine.Owner.Velocity", "vec3"},
    {"Engine.Owner.SystemXAxis", "vec3"},
    {"Engine.Owner.SystemYAxis", "vec3"},
    {"Engine.Owner.SystemZAxis", "vec3"},
    {"Engine.Owner.LWCTile", "vec4"},
    {"Engine.ExecIndex", "int"},
    {"Engine.Emitter.ID", PlumeEmitterIdTypeName},
    {"Engine.Owner.Rotation", "quat"},
    {"Engine.Owner.SystemLocalToWorld", "matrix"},
    {"Engine.Owner.SystemWorldToLocal", "matrix"},
    {"Engine.Owner.SystemLocalToWorldTransposed", "matrix"},
    {"Engine.Owner.SystemWorldToLocalTransposed", "matrix"},
    {"Engine.Owner.SystemLocalToWorldNoScale", "matrix"},
    {"Engine.Owner.SystemWorldToLocalNoScale", "matrix"},
    {"Engine.Owner.LODDistance", "float"},
    {"Engine.Owner.LODDistanceFraction", "float"},
    {"Engine.Owner.TimeSinceRendered", "float"},
    {"Engine.Owner.ExecutionState", PlumeExecutionStateTypeName},
    {"Engine.ExecutionCount", "int"},
    {"Engine.Emitter.NumParticles", "int"},
    {"Engine.Emitter.SimulationPosition", "position"},
    {"Engine.Emitter.TotalSpawnedParticles", "int"},
    {"Engine.Emitter.SpawnCountScale", "float"},
    {"Engine.System.NumEmittersAlive", "int"},
    {"Engine.System.SignificanceIndex", "int"},
    {"Engine.System.RandomSeed", "int"},
    {"Engine.System.CurrentTimeStep", "int"},
    {"Engine.System.NumTimeSteps", "int"},
    {"Engine.System.TimeStepFraction", "float"},
    {"Engine.System.NumParticles", "int"},
    {"Engine.System.NumEmitters", "int"},
    {"Engine.NumSystemInstances", "int"},
    {"Engine.GlobalSpawnCountScale", "float"},
    {"Engine.GlobalSystemCountScale", "float"},
    {"Engine.System.Age", "float"},
    {"Engine.System.TickCount", "int"},
    {"Emitter.Age", "float"},
    {"Emitter.LocalSpace", "bool"},
    {"Emitter.Determinism", "bool"},
    {"Emitter.OverrideGlobalSpawnCountScale", "bool"},
    {"Emitter.RandomSeed", "int"},
    {"Engine.Emitter.InstanceSeed", "int"},
    {"Emitter.SpawnGroup", "int"},
};

static_assert(sizeof(EngineConstantTable) / sizeof(EngineConstantTable[0]) ==
              PlumeEngineConstantCount);

constexpr PlumeEnumValue ExecutionStateValues[] = {
    {"Active", static_cast<int32>(PlumeExecutionState::Active)},
    {"Inactive", static_cast<int32>(PlumeExecutionState::Inactive)},
    {"InactiveClear", static_cast<int32>(PlumeExecutionState::InactiveClear)},
    {"Complete", static_cast<int32>(PlumeExecutionState::Complete)},
    // UE ENiagaraExecutionState::Disabled UMETA(Hidden).
    {"Disabled", static_cast<int32>(PlumeExecutionState::Disabled), true},
};

// UE FNiagaraEmitterID 속성 이름 그대로(PUD55 성분 이름).
constexpr PlumeStructMember EmitterIdMembers[] = {{"ID", PlumeTypes::Int}};

} // namespace

Span<const PlumeEngineConstant> PlumeEngineConstants() noexcept {
    return Span<const PlumeEngineConstant>(EngineConstantTable);
}

const PlumeEngineConstant* FindPlumeEngineConstant(StringView name) noexcept {
    for (const PlumeEngineConstant& constant : EngineConstantTable) {
        if (constant.name == name) {
            return &constant;
        }
    }

    return nullptr;
}

Result<void> RegisterPlumeEngineTypes() noexcept {
    if (auto state = PlumeTypeRegistry::RegisterEnum(
            PlumeExecutionStateTypeName, Span<const PlumeEnumValue>(ExecutionStateValues));
        !state) {
        return Result<void>::Failure(state.Error());
    }

    if (auto id = PlumeTypeRegistry::RegisterStruct(
            PlumeEmitterIdTypeName, Span<const PlumeStructMember>(EmitterIdMembers));
        !id) {
        return Result<void>::Failure(id.Error());
    }

    return Result<void>::Success();
}

Result<PlumeTypeId> PlumeEngineConstantType(const PlumeEngineConstant& constant) noexcept {
    if (constant.typeName == PlumeExecutionStateTypeName ||
        constant.typeName == PlumeEmitterIdTypeName) {
        if (auto registered = RegisterPlumeEngineTypes(); !registered) {
            return Result<PlumeTypeId>::Failure(registered.Error());
        }
    }

    return PlumeTypeRegistry::Find(constant.typeName);
}

} // namespace rocks
