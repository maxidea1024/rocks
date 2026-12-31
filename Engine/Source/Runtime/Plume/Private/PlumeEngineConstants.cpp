#include "PlumeEngineTypeTable.h"

#include <Plume/PlumeEngineConstants.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeCompileUsage.h>
#include <Plume/PlumeExecutionState.h>
#include <Plume/PlumeExecutionStateManagement.h>
#include <Plume/PlumeExecutionStateSource.h>
#include <Plume/PlumeScriptContext.h>
#include <Plume/PlumeRendererSourceMode.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeSpriteAlignment.h>
#include <Plume/PlumeSpriteFacing.h>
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
    // 보간 생성의 생성 정보 값(UE 번역기가 외부 상수로 다루는 두 이름 — 08.18.3절).
    {"Emitter.SpawnInterval", "float"},
    {"Emitter.InterpSpawnStartDt", "float"},
    // 시뮬레이션 단계 반복 정보(Rocks 이름 — UE는 셰이더 함수 SimulationStage_Get*만 둠, 단계
    // 스크립트만 읽는다: 08.32.6절 PUD513). 표 차례가 형식 근원 번호라 끝에만 더한다.
    {"Engine.SimulationStage.IterationIndex", "int"},
    {"Engine.SimulationStage.NumIterations", "int"},
    {"Engine.SimulationStage.LoopIndex", "int"},
    {"Engine.SimulationStage.NumLoops", "int"},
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

// UE ENiagaraExecutionStateSource·ENiagaraExecutionStateManagement 이름·값 그대로다(06.12.24절 —
// Management의 숨긴 Num은 개수 마커라 넣지 않는다. Source에는 Num이 없다).
constexpr PlumeEnumValue ExecutionStateSourceValues[] = {
    {"Scalability", static_cast<int32>(PlumeExecutionStateSource::Scalability)},
    {"Internal", static_cast<int32>(PlumeExecutionStateSource::Internal)},
    {"Owner", static_cast<int32>(PlumeExecutionStateSource::Owner)},
    {"InternalCompletion", static_cast<int32>(PlumeExecutionStateSource::InternalCompletion)},
};

constexpr PlumeEnumValue ExecutionStateManagementValues[] = {
    {"Awaken", static_cast<int32>(PlumeExecutionStateManagement::Awaken)},
    {"SleepAndLetParticlesFinish",
     static_cast<int32>(PlumeExecutionStateManagement::SleepAndLetParticlesFinish)},
    {"SleepAndClearParticles",
     static_cast<int32>(PlumeExecutionStateManagement::SleepAndClearParticles)},
    {"KillImmediately", static_cast<int32>(PlumeExecutionStateManagement::KillImmediately)},
    {"KillAfterParticlesFinish",
     static_cast<int32>(PlumeExecutionStateManagement::KillAfterParticlesFinish)},
};

// UE FNiagaraEmitterID 속성 이름 그대로(PUD55 성분 이름).
constexpr PlumeStructMember EmitterIdMembers[] = {{"ID", PlumeTypes::Int}};

// UE FNiagaraSpawnInfo·FNiagaraRandInfo 속성 이름·차례 그대로다(06.12.23절 — SpawnInfo는
// NiagaraClearEachFrame, PUD124).
constexpr PlumeStructMember SpawnInfoMembers[] = {{"Count", PlumeTypes::Int},
                                                  {"InterpStartDt", PlumeTypes::Float},
                                                  {"IntervalDt", PlumeTypes::Float},
                                                  {"SpawnGroup", PlumeTypes::Int}};
constexpr PlumeStructMember RandInfoMembers[] = {
    {"Seed1", PlumeTypes::Int}, {"Seed2", PlumeTypes::Int}, {"Seed3", PlumeTypes::Int}};

// UE FMeshTriCoordinate 속성 이름·차례 그대로다(09.20.8절 — 메시 포트가 쓰는 삼각형 좌표).
constexpr PlumeStructMember MeshTriCoordinateMembers[] = {{"Tri", PlumeTypes::Int},
                                                          {"BaryCoord", PlumeTypes::Vec3}};

// 컴파일 상수 enum이다(UE 열거 이름·값 그대로 — 06.12.11절 컴파일 상수).
constexpr PlumeEnumValue SimTargetValues[] = {
    {"CPUSim", static_cast<int32>(PlumeSimTarget::Cpu)},
    {"GPUComputeSim", static_cast<int32>(PlumeSimTarget::Gpu)},
};

constexpr PlumeEnumValue CompileUsageValues[] = {
    {"Spawn", static_cast<int32>(PlumeCompileUsage::Spawn)},
    {"Update", static_cast<int32>(PlumeCompileUsage::Update)},
    {"Event", static_cast<int32>(PlumeCompileUsage::Event)},
    {"SimulationStage", static_cast<int32>(PlumeCompileUsage::SimulationStage)},
    {"Default", static_cast<int32>(PlumeCompileUsage::Default)},
};

constexpr PlumeEnumValue ScriptContextValues[] = {
    {"System", static_cast<int32>(PlumeScriptContext::System)},
    {"Emitter", static_cast<int32>(PlumeScriptContext::Emitter)},
    {"Particle", static_cast<int32>(PlumeScriptContext::Particle)},
};

constexpr PlumeEnumValue FunctionDebugStateValues[] = {
    {"NoDebug", PlumeFunctionDebugStateNoDebug},
    {"Basic", PlumeFunctionDebugStateBasic},
};

// 렌더러 정보 포트 출력 enum이다(UE 항목 이름, 값은 리플렉션 enum — 9.14.2절).
constexpr PlumeEnumValue RendererSourceModeValues[] = {
    {"Particles", static_cast<int32>(PlumeRendererSourceMode::Particles)},
    {"Emitter", static_cast<int32>(PlumeRendererSourceMode::Emitter)},
};

constexpr PlumeEnumValue SpriteAlignmentValues[] = {
    {"Unaligned", static_cast<int32>(PlumeSpriteAlignment::Unaligned)},
    {"VelocityAligned", static_cast<int32>(PlumeSpriteAlignment::VelocityAligned)},
    {"CustomAlignment", static_cast<int32>(PlumeSpriteAlignment::CustomAlignment)},
    {"Automatic", static_cast<int32>(PlumeSpriteAlignment::Automatic)},
};

constexpr PlumeEnumValue SpriteFacingValues[] = {
    {"FaceCamera", static_cast<int32>(PlumeSpriteFacing::FaceCamera)},
    {"FaceCameraPlane", static_cast<int32>(PlumeSpriteFacing::FaceCameraPlane)},
    {"CustomFacingVector", static_cast<int32>(PlumeSpriteFacing::CustomFacingVector)},
    {"FaceCameraPosition", static_cast<int32>(PlumeSpriteFacing::FaceCameraPosition)},
    {"FaceCameraDistanceBlend", static_cast<int32>(PlumeSpriteFacing::FaceCameraDistanceBlend)},
    {"Automatic", static_cast<int32>(PlumeSpriteFacing::Automatic)},
};

const detail::PlumeEngineEnumEntry EngineEnums[] = {
    {PlumeExecutionStateTypeName, Span<const PlumeEnumValue>(ExecutionStateValues)},
    {PlumeExecutionStateSourceTypeName, Span<const PlumeEnumValue>(ExecutionStateSourceValues)},
    {PlumeExecutionStateManagementTypeName,
     Span<const PlumeEnumValue>(ExecutionStateManagementValues)},
    {PlumeSimTargetTypeName, Span<const PlumeEnumValue>(SimTargetValues)},
    {PlumeCompileUsageTypeName, Span<const PlumeEnumValue>(CompileUsageValues)},
    {PlumeScriptContextTypeName, Span<const PlumeEnumValue>(ScriptContextValues)},
    {PlumeFunctionDebugStateTypeName, Span<const PlumeEnumValue>(FunctionDebugStateValues)},
    {PlumeRendererSourceModeTypeName, Span<const PlumeEnumValue>(RendererSourceModeValues)},
    {PlumeSpriteAlignmentTypeName, Span<const PlumeEnumValue>(SpriteAlignmentValues)},
    {PlumeSpriteFacingTypeName, Span<const PlumeEnumValue>(SpriteFacingValues)},
};

} // namespace

namespace detail {

bool IsPlumeEngineTypeName(StringView name) noexcept {
    for (const PlumeEngineEnumEntry& entry : EngineEnums) {
        if (EqualsIgnoringAsciiCase(entry.name, name)) {
            return true;
        }
    }

    for (const PlumeEngineEnumEntry& entry : PlumeLibraryEnumEntries()) {
        if (EqualsIgnoringAsciiCase(entry.name, name)) {
            return true;
        }
    }

    return EqualsIgnoringAsciiCase(PlumeEmitterIdTypeName, name) ||
           EqualsIgnoringAsciiCase(PlumeSpawnInfoTypeName, name) ||
           EqualsIgnoringAsciiCase(PlumeRandInfoTypeName, name) ||
           EqualsIgnoringAsciiCase(PlumeMeshTriCoordinateTypeName, name);
}

} // namespace detail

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
    for (const detail::PlumeEngineEnumEntry& entry : EngineEnums) {
        if (auto registered = PlumeTypeRegistry::RegisterEnum(entry.name, entry.values);
            !registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    for (const detail::PlumeEngineEnumEntry& entry : detail::PlumeLibraryEnumEntries()) {
        if (auto registered = PlumeTypeRegistry::RegisterEnum(entry.name, entry.values);
            !registered) {
            return Result<void>::Failure(registered.Error());
        }
    }

    if (auto id = PlumeTypeRegistry::RegisterStruct(
            PlumeEmitterIdTypeName, Span<const PlumeStructMember>(EmitterIdMembers));
        !id) {
        return Result<void>::Failure(id.Error());
    }

    PlumeStructOptions clearEachFrame;
    clearEachFrame.clearEachFrame = true;
    if (auto id = PlumeTypeRegistry::RegisterStruct(PlumeSpawnInfoTypeName,
                                                    Span<const PlumeStructMember>(SpawnInfoMembers),
                                                    clearEachFrame);
        !id) {
        return Result<void>::Failure(id.Error());
    }

    if (auto id = PlumeTypeRegistry::RegisterStruct(PlumeRandInfoTypeName,
                                                    Span<const PlumeStructMember>(RandInfoMembers));
        !id) {
        return Result<void>::Failure(id.Error());
    }

    if (auto id = PlumeTypeRegistry::RegisterStruct(
            PlumeMeshTriCoordinateTypeName,
            Span<const PlumeStructMember>(MeshTriCoordinateMembers));
        !id) {
        return Result<void>::Failure(id.Error());
    }

    return Result<void>::Success();
}

Result<PlumeTypeId> PlumeEngineConstantType(const PlumeEngineConstant& constant) noexcept {
    if (detail::IsPlumeEngineTypeName(constant.typeName)) {
        if (auto registered = RegisterPlumeEngineTypes(); !registered) {
            return Result<PlumeTypeId>::Failure(registered.Error());
        }
    }

    return PlumeTypeRegistry::Find(constant.typeName);
}

} // namespace rocks
