#include "PlumeAllocator.h"
#include "PlumeLog.h"
#include "PlumeProgramChecks.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {
namespace {

// 생성 프레임 새 행의 짧은 갱신 dt와 그 역수다(PUD131 — UE UpdateSystemInstances 2127–2165).
constexpr float ShortUpdateDeltaTime = 0.0001f;
constexpr float ShortUpdateInverseDeltaTime = 10000.0f;
// 이 dt보다 작으면 이미터 tick을 건너뛴다(UE CachedDeltaSeconds < SMALL_NUMBER — Tick_Concurrent).
constexpr float EmitterTickMinDeltaTime = 1.0e-8f;

constexpr usize SpawnPlan = 0;
constexpr usize UpdatePlan = 1;
constexpr uint32 InstanceDataSet = 0;
constexpr uint32 ParameterDataSet = 1;
// 시스템 스크립트의 데이터셋 수다(인스턴스만, 또는 인스턴스 + 매개변수 열).
constexpr uint32 InstanceOnlyDataSets = 1;
constexpr uint32 InstanceAndParameterDataSets = 2;
// 시스템 스크립트 입력 계획의 이미터 번호다(시스템 단계 — 이미터 없음).
constexpr int32 SystemScriptEmitter = -1;

// 생성 정보 struct 성분 수다(float InterpStartDt·IntervalDt → int32 Count·SpawnGroup — 8.16.6절).
constexpr uint32 SpawnInfoFloats = 2;
constexpr uint32 SpawnInfoInts = 2;

bool HasParameters(const PlumeCompiledScriptData& script) noexcept {
    return script.parameterLayout.VariableCount() > 0;
}

// 시스템 스크립트 프로그램을 읽고 묶음 계약(데이터셋 수·uniform 수·열)을 본다.
Result<void> LoadSystemProgram(const PlumeCompiledScriptData& script,
                               const PlumeDataSetLayout& instanceLayout,
                               PlumeVmProgram& out) noexcept {
    PlumeVmLoadRejection rejection;
    if (auto loaded = PlumeVmProgram::Load(script.bytecode.View(), out, rejection); !loaded) {
        return Result<void>::Failure(loaded.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    if (out.ExternalCount() != 0) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const bool hasParameters = HasParameters(script);
    const uint32 dataSets = hasParameters ? InstanceAndParameterDataSets : InstanceOnlyDataSets;
    if (out.DataSetCount() != dataSets || out.UniformCount() != script.stats.uniformCount ||
        !detail::PlumeInputsMatch(out.DataSet(InstanceDataSet), instanceLayout) ||
        !detail::PlumeWritesEveryColumn(out, InstanceDataSet, instanceLayout)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!hasParameters) {
        return Result<void>::Success();
    }

    const PlumeVmDataSetLayout& parameters = out.DataSet(ParameterDataSet);
    const bool noOutputs =
        parameters.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Float)] == 0 &&
        parameters.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Int32)] == 0 &&
        parameters.outputs[detail::PlumeKindIndex(PlumeVmComponentKind::Half)] == 0;
    if (!noOutputs || !detail::PlumeInputsMatch(parameters, script.parameterLayout)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

// 실행 상태 열(int32 하나) 번호가 layout 안인가. 열 없음(PlumeNoControlColumn)도 받는다.
bool StateColumnValid(const PlumeDataSetLayout& layout, int32 column) noexcept {
    if (column == PlumeNoControlColumn) {
        return true;
    }

    if (column < 0 || column >= layout.VariableCount()) {
        return false;
    }

    const PlumeDataSetVariable variable = layout.Variable(column);
    return variable.floatCount == 0 && variable.int32Count == 1 && variable.halfCount == 0;
}

bool SpawnInfoColumnValid(const PlumeDataSetLayout& layout, int32 column) noexcept {
    if (column < 0 || column >= layout.VariableCount()) {
        return false;
    }

    const PlumeDataSetVariable variable = layout.Variable(column);
    return variable.floatCount == SpawnInfoFloats && variable.int32Count == SpawnInfoInts &&
           variable.halfCount == 0;
}

bool ControlColumnsValid(const PlumeCompiledSystemData& data) noexcept {
    if (!StateColumnValid(data.instanceLayout, data.systemExecutionState)) {
        return false;
    }

    for (const PlumeCompiledEmitterData& emitter : data.emitters) {
        if (!StateColumnValid(data.instanceLayout, emitter.executionState)) {
            return false;
        }

        for (const int32 column : emitter.spawnInfos) {
            if (!SpawnInfoColumnValid(data.instanceLayout, column)) {
                return false;
            }
        }
    }

    return true;
}

// 실행 상태 열 값을 읽는다. 열이 없으면 Disabled(UE GetSafe 기본값)다. 값이 enum 밖이면 거짓이다.
bool ReadExecutionState(const PlumeDataSetLayout& layout, const ParticleBuffer& buffer,
                        int32 column, int32 row, PlumeExecutionState& out) noexcept {
    if (column == PlumeNoControlColumn) {
        out = PlumeExecutionState::Disabled;
        return true;
    }

    const PlumeDataSetVariable variable = layout.Variable(column);
    const int32 value = buffer.Int32Component(variable.int32Start)[static_cast<usize>(row)];
    if (value < static_cast<int32>(PlumeExecutionState::Active) ||
        value > static_cast<int32>(PlumeExecutionState::Disabled)) {
        return false;
    }

    out = static_cast<PlumeExecutionState>(value);
    return true;
}

PlumeSpawnRequest ReadSpawnRequest(const PlumeDataSetLayout& layout, const ParticleBuffer& buffer,
                                   int32 column, int32 row) noexcept {
    const PlumeDataSetVariable variable = layout.Variable(column);
    const usize index = static_cast<usize>(row);
    PlumeSpawnRequest request;
    request.interpStartDt = buffer.FloatComponent(variable.floatStart)[index];
    request.intervalDt = buffer.FloatComponent(variable.floatStart + 1)[index];
    request.count = buffer.Int32Component(variable.int32Start)[index];
    request.spawnGroup = buffer.Int32Component(variable.int32Start + 1)[index];
    return request;
}

PlumeScriptInputSources InstanceSources(PlumeSystemInstance& instance,
                                        const PlumeEngineFrame& frame,
                                        Span<const int32> userIndices,
                                        Span<uint8> userWarnings) noexcept {
    PlumeScriptInputSources sources;
    sources.frame = &frame;
    sources.users = &instance.Users();
    sources.userIndices = userIndices;
    sources.userWarnings = userWarnings;
    return sources;
}

} // namespace

PlumeSystemBatch::PlumeSystemBatch() noexcept
    : userNames_(detail::PlumeAllocator()), userTypes_(detail::PlumeAllocator()),
      userValues_(detail::PlumeAllocator()), emitterSettings_(detail::PlumeAllocator()),
      emitterInitialStates_(detail::PlumeAllocator()), plans_(detail::PlumeAllocator()),
      spawnUniforms_(detail::PlumeAllocator()), updateUniforms_(detail::PlumeAllocator()),
      shortUniforms_(detail::PlumeAllocator()), emitterScripts_(detail::PlumeAllocator()),
      instances_(detail::PlumeAllocator()), running_(detail::PlumeAllocator()),
      pending_(detail::PlumeAllocator()) {
}

PlumeSystemBatch::~PlumeSystemBatch() noexcept = default;

Result<UniquePtr<PlumeSystemBatch>>
PlumeSystemBatch::Create(const PlumeSystemSimSettings& settings) noexcept {
    using BatchResult = Result<UniquePtr<PlumeSystemBatch>>;
    auto made = UniquePtr<PlumeSystemBatch>::TryMake(detail::PlumeAllocator());
    if (!made) {
        return BatchResult::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(settings); !initialized) {
        return BatchResult::Failure(initialized.Error());
    }

    return BatchResult::Success(Move(made.Value()));
}

Result<void> PlumeSystemBatch::Initialize(const PlumeSystemSimSettings& settings) noexcept {
    if (settings.compiled == nullptr ||
        settings.emitters.Size() != settings.compiled->emitters.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    compiled_ = settings.compiled;
    determinism_ = settings.determinism;
    randomSeed_ = settings.randomSeed;
    const PlumeCompiledSystemData& data = *compiled_;
    if (auto loaded = LoadSystemProgram(data.systemSpawn, data.instanceLayout, spawnProgram_);
        !loaded) {
        return loaded;
    }

    if (auto loaded = LoadSystemProgram(data.systemUpdate, data.instanceLayout, updateProgram_);
        !loaded) {
        return loaded;
    }

    if (!ControlColumnsValid(data)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const PlumeCompiledScriptData* const scripts[] = {&data.systemSpawn, &data.systemUpdate};
    for (const PlumeCompiledScriptData* script : scripts) {
        auto plan = PlumeScriptInputPlan::Build(*script, data, SystemScriptEmitter);
        if (!plan) {
            return Result<void>::Failure(plan.Error());
        }

        if (auto pushed = plans_.TryPushBack(Move(plan.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto initialized = spawnParameters_.Init(data.systemSpawn.parameterLayout); !initialized) {
        return initialized;
    }

    if (auto initialized = updateParameters_.Init(data.systemUpdate.parameterLayout);
        !initialized) {
        return initialized;
    }

    if (auto initialized = instanceData_.Init(data.instanceLayout); !initialized) {
        return initialized;
    }

    const usize spawnSlots = plans_[SpawnPlan].UniformCount();
    const usize updateSlots = plans_[UpdatePlan].UniformCount();
    if (auto resized = spawnUniforms_.TryResize(spawnSlots); !resized) {
        return resized;
    }

    if (auto resized = updateUniforms_.TryResize(updateSlots); !resized) {
        return resized;
    }

    if (auto resized = shortUniforms_.TryResize(updateSlots); !resized) {
        return resized;
    }

    for (uint32& slot : spawnUniforms_) {
        slot = 0;
    }

    for (uint32& slot : updateUniforms_) {
        slot = 0;
    }

    for (uint32& slot : shortUniforms_) {
        slot = 0;
    }

    plans_[SpawnPlan].FillConstants(spawnUniforms_.View());
    plans_[UpdatePlan].FillConstants(updateUniforms_.View());
    plans_[UpdatePlan].FillConstants(shortUniforms_.View());
    for (usize index = 0; index < settings.emitters.Size(); ++index) {
        const PlumeEmitterSimSettings& emitter = settings.emitters[index];
        const PlumeCompiledEmitterData& compiledEmitter = data.emitters[index];
        PlumeExecutionState state = PlumeExecutionState::Active;
        if (!compiledEmitter.enabled) {
            state = PlumeExecutionState::Disabled;
        } else if (emitter.simTarget != PlumeSimTarget::Cpu) {
            state = PlumeExecutionState::Disabled;
            Log::Warning(LogPlume,
                         "Emitter {Name} uses GPU simulation, which is not supported yet; the "
                         "emitter is disabled",
                         compiledEmitter.name.View());
        } else if (emitter.interpolatedSpawn != PlumeInterpolatedSpawnMode::NoInterpolation) {
            state = PlumeExecutionState::Disabled;
            Log::Warning(LogPlume,
                         "Emitter {Name} uses interpolated spawning, which is not supported yet; "
                         "the emitter is disabled",
                         compiledEmitter.name.View());
        }

        if (auto pushed = emitterSettings_.TryPushBack(emitter); !pushed) {
            return pushed;
        }

        if (auto pushed = emitterInitialStates_.TryPushBack(state); !pushed) {
            return pushed;
        }

        // 입자 스크립트는 Active로 시작하는 이미터만 읽는다(꺼짐·GPU·보간은 돌지 않는다).
        UniquePtr<PlumeEmitterScripts> scripts;
        if (state == PlumeExecutionState::Active) {
            auto made = UniquePtr<PlumeEmitterScripts>::TryMake(detail::PlumeAllocator());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto loaded = made.Value()->Load(data, static_cast<int32>(index), emitter);
                !loaded) {
                return loaded;
            }

            scripts = Move(made.Value());
        }

        if (auto pushed = emitterScripts_.TryPushBack(Move(scripts)); !pushed) {
            return pushed;
        }
    }

    for (const PlumeSimUserParameter& user : settings.userParameters) {
        auto name = userNames_.TryEmplaceBack(detail::PlumeAllocator());
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto assigned = name.Value()->TryAssign(user.name); !assigned) {
            return assigned;
        }

        if (auto pushed = userTypes_.TryPushBack(user.type); !pushed) {
            return pushed;
        }

        auto value = userValues_.TryEmplaceBack(detail::PlumeAllocator());
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto resized = value.Value()->TryResize(user.value.Size()); !resized) {
            return resized;
        }

        if (!user.value.IsEmpty()) {
            platform::MemoryCopy(value.Value()->Data(), user.value.Data(), user.value.Size());
        }
    }

    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::InitializeUsers(PlumeSystemInstance& instance) noexcept {
    PlumeParameterStore& users = instance.users_;
    for (usize index = 0; index < userNames_.Size(); ++index) {
        auto added = users.AddParameter(userNames_[index].View(), userTypes_[index]);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const Span<const uint8> value = userValues_[index].View();
        if (value.IsEmpty()) {
            continue;
        }

        if (userTypes_[index] == PlumeTypes::Position) {
            if (value.Size() != sizeof(Vec3d)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Vec3d position;
            platform::MemoryCopy(&position, value.Data(), sizeof(Vec3d));
            if (auto set = users.SetPosition(userNames_[index].View(), position); !set) {
                return set;
            }

            continue;
        }

        if (auto set = users.SetValueAt(added.Value(), value); !set) {
            return set;
        }
    }

    const usize userCount = compiled_->userNames.Size();
    if (auto resized = instance.userIndices_.TryResize(userCount); !resized) {
        return resized;
    }

    if (auto resized = instance.userWarnings_.TryResize(userCount); !resized) {
        return resized;
    }

    for (uint8& warning : instance.userWarnings_) {
        warning = PlumeUserNotWarned;
    }

    PlumeResolveUserIndices(*compiled_, users, instance.userIndices_.View());
    return Result<void>::Success();
}

Result<PlumeSystemInstance*>
PlumeSystemBatch::AddInstance(const PlumeInstanceSimSettings& instanceSettings,
                              RandomStream& stream) noexcept {
    using InstanceResult = Result<PlumeSystemInstance*>;
    if (disabled_) {
        return InstanceResult::Failure(ErrorCode::WrongContext);
    }

    auto made = UniquePtr<PlumeSystemInstance>::TryMake(detail::PlumeAllocator());
    if (!made) {
        return InstanceResult::Failure(made.Error());
    }

    PlumeSystemInstance& instance = *made.Value();
    instance.batch_ = this;
    if (auto users = InitializeUsers(instance); !users) {
        return InstanceResult::Failure(users.Error());
    }

    const usize emitterCount = compiled_->emitters.Size();
    if (auto resized = instance.emitterFrames_.TryResize(emitterCount); !resized) {
        return InstanceResult::Failure(resized.Error());
    }

    Array<int32> seeds(detail::PlumeAllocator());
    if (auto resized = seeds.TryResize(emitterCount); !resized) {
        return InstanceResult::Failure(resized.Error());
    }

    bool hasActiveEmitters = false;
    for (usize index = 0; index < emitterCount; ++index) {
        auto emitter = UniquePtr<PlumeEmitterInstance>::TryMake(detail::PlumeAllocator());
        if (!emitter) {
            return InstanceResult::Failure(emitter.Error());
        }

        const PlumeEmitterSimSettings& settings = emitterSettings_[index];
        emitter.Value()->InitializeState(emitterInitialStates_[index]);
        hasActiveEmitters =
            hasActiveEmitters || emitterInitialStates_[index] != PlumeExecutionState::Disabled;
        if (auto reset =
                emitter.Value()->ResetSpawnRequests(compiled_->emitters[index].spawnInfos.Size());
            !reset) {
            return InstanceResult::Failure(reset.Error());
        }

        if (emitterScripts_[index].Get() != nullptr) {
            if (auto particles = emitter.Value()->InitializeParticles(*emitterScripts_[index]);
                !particles) {
                return InstanceResult::Failure(particles.Error());
            }
        }

        PlumeEngineEmitterFrame& frame = emitter.Value()->MutableFrame();
        frame.id = static_cast<int32>(index);
        frame.randomSeed =
            PlumeSeedWithOffset(settings.randomSeed, instanceSettings.randomSeedOffset);
        frame.localSpace = settings.localSpace;
        frame.determinism = settings.determinism;
        if (auto pushed = instance.emitters_.TryPushBack(Move(emitter.Value())); !pushed) {
            return InstanceResult::Failure(pushed.Error());
        }
    }

    if (auto reserved = instances_.TryReserve(instances_.Size() + 1); !reserved) {
        return InstanceResult::Failure(reserved.Error());
    }

    if (auto reserved = pending_.TryReserve(pending_.Size() + 1); !reserved) {
        return InstanceResult::Failure(reserved.Error());
    }

    PlumeSystemSimSettings settings;
    settings.compiled = compiled_;
    settings.determinism = determinism_;
    settings.randomSeed = randomSeed_;
    settings.emitters = emitterSettings_.View();
    instance.randomSeed_ =
        PlumeDrawInstanceSeeds(settings, stream, seeds.View(), hasActiveEmitters);
    instance.randomSeedOffset_ = instanceSettings.randomSeedOffset;
    for (usize index = 0; index < emitterCount; ++index) {
        instance.emitters_[index]->MutableFrame().instanceSeed = seeds[index];
    }

    PlumeSystemInstance* result = made.Value().Get();
    if (hasActiveEmitters) {
        instance.state_ = PlumeSystemInstanceState::PendingSpawn;
        instance.actual_ = PlumeExecutionState::Active;
        (void)pending_.TryPushBack(result); // 위에서 자리를 잡았다
    } else {
        // UE Activate → Complete(true): 실제·요청 상태 모두 Complete다.
        instance.state_ = PlumeSystemInstanceState::None;
        instance.actual_ = PlumeExecutionState::Complete;
        instance.requested_ = PlumeExecutionState::Complete;
    }

    (void)instances_.TryPushBack(Move(made.Value())); // 위에서 자리를 잡았다
    return InstanceResult::Success(result);
}

Result<PlumeSystemInstance*>
PlumeSystemBatch::AddInstance(const PlumeInstanceSimSettings& instanceSettings) noexcept {
    if (hostRandom_ == nullptr) {
        return Result<PlumeSystemInstance*>::Failure(ErrorCode::WrongContext);
    }

    return AddInstance(instanceSettings, *hostRandom_);
}

Result<void> PlumeSystemBatch::RemoveInstance(PlumeSystemInstance* instance) noexcept {
    usize owned = instances_.Size();
    for (usize index = 0; index < instances_.Size(); ++index) {
        if (instances_[index].Get() == instance) {
            owned = index;
            break;
        }
    }

    if (instance == nullptr || owned == instances_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (instance->state_ == PlumeSystemInstanceState::Running) {
        const int32 row = instance->row_;
        if (auto removed = instanceData_.RemoveRowSwap(row); !removed) {
            return removed;
        }

        const usize last = running_.Size() - 1;
        const usize index = static_cast<usize>(row);
        if (index != last) {
            running_[index] = running_[last];
            running_[index]->row_ = row;
        }

        (void)running_.TryRemoveAt(last);
    } else if (instance->state_ == PlumeSystemInstanceState::PendingSpawn) {
        for (usize index = 0; index < pending_.Size(); ++index) {
            if (pending_[index] == instance) {
                (void)pending_.TryRemoveAt(index);
                break;
            }
        }
    }

    return instances_.TryRemoveAtSwap(owned);
}

Result<void> PlumeSystemBatch::Tick(const PlumeBatchTickArgs& args) noexcept {
    if (!math::IsFinite(args.deltaTime) || args.deltaTime < 0.0f ||
        !math::IsFinite(args.worldDeltaTime) || args.worldDeltaTime < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (disabled_) {
        return Result<void>::Success();
    }

    vmOptions_ = args.vmOptions;
    scheduler_ = args.scheduler;
    const int32 existing = static_cast<int32>(running_.Size());
    const int32 spawnCount = static_cast<int32>(pending_.Size());
    if (existing + spawnCount == 0) {
        return Result<void>::Success();
    }

    if (auto reserved = running_.TryReserve(running_.Size() + pending_.Size()); !reserved) {
        Disable("could not grow the instance list", reserved.Error());
        return Result<void>::Success();
    }

    for (PlumeSystemInstance* instance : running_) {
        GatherFrame(*instance, args, existing);
    }

    for (PlumeSystemInstance* instance : pending_) {
        GatherFrame(*instance, args, existing);
        instance->state_ = PlumeSystemInstanceState::Running;
        instance->row_ = static_cast<int32>(running_.Size());
        (void)running_.TryPushBack(instance); // 위에서 자리를 잡았다
    }

    pending_.Clear();
    if (auto filled = FillParameters(); !filled) {
        Disable("could not fill the instance parameters", filled.Error());
        return Result<void>::Success();
    }

    if (spawnCount > 0) {
        if (auto spawned = RunSpawn(existing, spawnCount); !spawned) {
            Disable("the system spawn script failed", spawned.Error());
            return Result<void>::Success();
        }
    }

    if (auto updated = RunUpdate(existing, spawnCount); !updated) {
        Disable("the system update script failed", updated.Error());
        return Result<void>::Success();
    }

    TransferResults();
    if (disabled_) {
        return Result<void>::Success();
    }

    if (args.deltaTime >= EmitterTickMinDeltaTime) {
        TickEmitters(args);
    }

    if (auto completed = CompleteInstances(); !completed) {
        Disable("could not remove completed instances", completed.Error());
        return Result<void>::Success();
    }

    ++tickCount_;
    return Result<void>::Success();
}

void PlumeSystemBatch::GatherFrame(PlumeSystemInstance& instance, const PlumeBatchTickArgs& args,
                                   int32 runningBefore) noexcept {
    PlumeEngineFrame& frame = instance.frame_;
    frame.worldDeltaTime = args.worldDeltaTime;
    frame.deltaTime = args.deltaTime;
    frame.inverseDeltaTime = args.deltaTime > 0.0f ? 1.0f / args.deltaTime : 0.0f;
    frame.time = args.time;
    frame.realTime = args.realTime;
    frame.qualityLevel = args.qualityLevel;
    frame.numSystemInstances = runningBefore;
    frame.ownerExecutionState = instance.requested_;
    frame.systemAge = instance.age_;
    frame.systemTickCount = instance.tickCount_;
    frame.systemRandomSeed = PlumeSeedWithOffset(instance.randomSeed_, instance.randomSeedOffset_);
    int32 particles = 0;
    int32 alive = 0;
    for (usize index = 0; index < instance.emitters_.Size(); ++index) {
        const PlumeEmitterInstance& emitter = *instance.emitters_[index];
        PlumeEngineEmitterFrame& emitterFrame = instance.emitterFrames_[index];
        // Disabled 이미터는 입자 수만 0으로 쓰고 나머지는 마지막으로 모은 값(처음부터 Disabled면
        // 기본값)을 둔다(UE GatherInstanceParameters — 8.16.6절 구현 세부).
        if (emitter.ExecutionState() == PlumeExecutionState::Disabled) {
            emitterFrame.numParticles = 0;
            continue;
        }

        emitterFrame = emitter.Frame();
        emitterFrame.numParticles = emitter.NumParticles();
        particles += emitterFrame.numParticles;
        ++alive;
    }

    frame.systemNumParticles = particles;
    frame.systemNumEmitters = static_cast<int32>(instance.emitters_.Size());
    frame.systemNumEmittersAlive = alive;
    frame.emitters = instance.emitterFrames_.View();
    instance.age_ += args.deltaTime;
    ++instance.tickCount_;
}

Result<void> PlumeSystemBatch::FillParameters() noexcept {
    const usize rows = running_.Size();
    if (auto resized = spawnParameters_.Resize(rows); !resized) {
        return resized;
    }

    if (auto resized = updateParameters_.Resize(rows); !resized) {
        return resized;
    }

    const bool spawnHasParameters = HasParameters(compiled_->systemSpawn);
    const bool updateHasParameters = HasParameters(compiled_->systemUpdate);
    for (usize row = 0; row < rows; ++row) {
        PlumeSystemInstance& instance = *running_[row];
        const PlumeScriptInputSources sources = InstanceSources(
            instance, instance.frame_, instance.userIndices_.View(), instance.userWarnings_.View());
        if (spawnHasParameters) {
            plans_[SpawnPlan].FillParameterRow(spawnParameters_.FloatColumns(),
                                               spawnParameters_.Int32Columns(), row, sources);
        }

        if (updateHasParameters) {
            plans_[UpdatePlan].FillParameterRow(updateParameters_.FloatColumns(),
                                                updateParameters_.Int32Columns(), row, sources);
        }
    }

    // 시스템 단계 uniform은 전역 값뿐이라 첫 인스턴스 프레임으로 채운다(8.16.6절).
    PlumeSystemInstance& first = *running_[0];
    const PlumeScriptInputSources sources =
        InstanceSources(first, first.frame_, first.userIndices_.View(), first.userWarnings_.View());
    plans_[SpawnPlan].FillUniforms(spawnUniforms_.View(), sources);
    plans_[UpdatePlan].FillUniforms(updateUniforms_.View(), sources);
    PlumeEngineFrame shortFrame = first.frame_;
    shortFrame.deltaTime = ShortUpdateDeltaTime;
    shortFrame.inverseDeltaTime = ShortUpdateInverseDeltaTime;
    const PlumeScriptInputSources shortSources =
        InstanceSources(first, shortFrame, first.userIndices_.View(), first.userWarnings_.View());
    plans_[UpdatePlan].FillUniforms(shortUniforms_.View(), shortSources);
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::RunSpawn(int32 existing, int32 spawnCount) noexcept {
    if (auto begun = instanceData_.BeginSimulate(); !begun) {
        return Result<void>::Failure(begun.Error());
    }

    const int32 total = existing + spawnCount;
    if (auto allocated = instanceData_.Allocate(total, true); !allocated) {
        instanceData_.EndSimulate(false);
        return allocated;
    }

    const PlumeVmDataSetBinding instances =
        instanceData_.MakeVmBinding(existing, existing, ParticleBindingInput::Destination);
    if (auto executed = Execute(spawnProgram_, spawnUniforms_.View(), instances, spawnParameters_,
                                HasParameters(compiled_->systemSpawn), existing, spawnCount,
                                PlumeSystemRunSpawn);
        !executed) {
        instanceData_.EndSimulate(false);
        return executed;
    }

    instanceData_.SetDestinationCount(total);
    instanceData_.EndSimulate();
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::RunUpdate(int32 existing, int32 spawnCount) noexcept {
    if (auto begun = instanceData_.BeginSimulate(); !begun) {
        return Result<void>::Failure(begun.Error());
    }

    const int32 total = existing + spawnCount;
    if (auto allocated = instanceData_.Allocate(total); !allocated) {
        instanceData_.EndSimulate(false);
        return allocated;
    }

    const bool hasParameters = HasParameters(compiled_->systemUpdate);
    if (existing > 0) {
        const PlumeVmDataSetBinding instances =
            instanceData_.MakeVmBinding(0, 0, ParticleBindingInput::Current);
        if (auto executed =
                Execute(updateProgram_, updateUniforms_.View(), instances, updateParameters_,
                        hasParameters, 0, existing, PlumeSystemRunUpdate);
            !executed) {
            instanceData_.EndSimulate(false);
            return executed;
        }
    }

    if (spawnCount > 0) {
        const PlumeVmDataSetBinding instances =
            instanceData_.MakeVmBinding(existing, existing, ParticleBindingInput::Current);
        if (auto executed =
                Execute(updateProgram_, shortUniforms_.View(), instances, updateParameters_,
                        hasParameters, existing, spawnCount, PlumeSystemRunShortUpdate);
            !executed) {
            instanceData_.EndSimulate(false);
            return executed;
        }
    }

    instanceData_.SetDestinationCount(total);
    instanceData_.EndSimulate();
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::Execute(const PlumeVmProgram& program, Span<const uint32> uniforms,
                                       const PlumeVmDataSetBinding& instances,
                                       const PlumeParameterColumns& parameters, bool hasParameters,
                                       int32 inputOffset, int32 rowCount, uint32 run) noexcept {
    const PlumeVmDataSetBinding dataSets[] = {instances, parameters.Binding(inputOffset)};
    PlumeVmExecuteArgs args;
    args.rowCount = rowCount;
    args.uniforms = uniforms;
    args.dataSets = Span<const PlumeVmDataSetBinding>(
        dataSets, hasParameters ? InstanceAndParameterDataSets : InstanceOnlyDataSets);
    args.randomSeed = PlumeSystemRunSeed(tickCount_, run);
    args.options = vmOptions_;
    args.scheduler = scheduler_;
    auto report = ExecutePlumeVm(program, args);
    if (!report) {
        return Result<void>::Failure(report.Error());
    }

    // 시스템 스크립트는 행을 버리지 않는다(8.16.6절 — 남긴 행 수는 acquire_index가 있을 때만 뜻이
    // 있다).
    if (program.UsesAcquireIndex(InstanceDataSet) &&
        report.Value().outputCount[InstanceDataSet] != rowCount) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return Result<void>::Success();
}

void PlumeSystemBatch::TransferResults() noexcept {
    const PlumeCompiledSystemData& data = *compiled_;
    const PlumeDataSetLayout& layout = data.instanceLayout;
    const ParticleBuffer& buffer = *instanceData_.CurrentData();
    for (usize row = 0; row < running_.Size(); ++row) {
        PlumeSystemInstance& instance = *running_[row];
        const int32 bufferRow = static_cast<int32>(row);
        PlumeExecutionState systemState = PlumeExecutionState::Disabled;
        if (!ReadExecutionState(layout, buffer, data.systemExecutionState, bufferRow,
                                systemState)) {
            Disable("the system script wrote an invalid execution state", ErrorCode::CorruptData);
            return;
        }

        instance.SetActualExecutionState(systemState);
        if (instance.actual_ == PlumeExecutionState::Disabled) {
            continue;
        }

        for (usize index = 0; index < instance.emitters_.Size(); ++index) {
            PlumeEmitterInstance& emitter = *instance.emitters_[index];
            if (emitter.IsComplete()) {
                continue;
            }

            const PlumeCompiledEmitterData& compiledEmitter = data.emitters[index];
            PlumeExecutionState emitterState = PlumeExecutionState::Disabled;
            if (!ReadExecutionState(layout, buffer, compiledEmitter.executionState, bufferRow,
                                    emitterState)) {
                Disable("the system script wrote an invalid emitter execution state",
                        ErrorCode::CorruptData);
                return;
            }

            emitter.SetExecutionState(emitterState);
            const Span<PlumeSpawnRequest> requests = emitter.MutableSpawnRequests();
            if (requests.Size() != compiledEmitter.spawnInfos.Size()) {
                platform::Fatal("Plume emitter spawn requests do not match its spawn info columns");
            }

            for (usize info = 0; info < requests.Size(); ++info) {
                requests[info] =
                    ReadSpawnRequest(layout, buffer, compiledEmitter.spawnInfos[info], bufferRow);
            }
        }
    }
}

void PlumeSystemBatch::TickEmitters(const PlumeBatchTickArgs& args) noexcept {
    // UE Tick_Concurrent: 끝난 인스턴스는 건너뛰고, tick할 이미터(ShouldTick)의 PreTick을 slot
    // 차례로 모두 돈 뒤 Tick을 slot 차례로 돈다(PreTick은 ShouldTick을 바꾸지 않는다).
    const ParticleBuffer* instances = instanceData_.CurrentData();
    for (usize row = 0; row < running_.Size(); ++row) {
        PlumeSystemInstance& instance = *running_[row];
        if (instance.actual_ == PlumeExecutionState::Complete ||
            instance.actual_ == PlumeExecutionState::Disabled) {
            continue;
        }

        for (UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
            if (emitter->ShouldTick()) {
                emitter->PreTick();
            }
        }

        PlumeScriptInputSources sources = InstanceSources(
            instance, instance.frame_, instance.userIndices_.View(), instance.userWarnings_.View());
        sources.instances = instances;
        sources.instanceRow = static_cast<int32>(row);
        for (usize index = 0; index < instance.emitters_.Size(); ++index) {
            PlumeEmitterInstance& emitter = *instance.emitters_[index];
            if (emitter.ShouldTick()) {
                emitter.Tick(args.deltaTime, sources, instance.emitterFrames_[index],
                             args.vmOptions, args.scheduler);
            }
        }
    }
}

Result<void> PlumeSystemBatch::CompleteInstances() noexcept {
    // 앞에서부터 보고, 지운 자리로 옮겨 온 마지막 행은 같은 번호로 다시 본다(UE Tick_GameThread의
    // FinalizeTick_GameThread 차례 — 행 번호는 ExecIndex·VM 난수에 들어간다).
    usize index = 0;
    while (index < running_.Size()) {
        PlumeSystemInstance& instance = *running_[index];
        if (!InstanceFinished(instance)) {
            ++index;
            continue;
        }

        if (auto removed = instanceData_.RemoveRowSwap(static_cast<int32>(index)); !removed) {
            return removed;
        }

        const usize last = running_.Size() - 1;
        if (index != last) {
            running_[index] = running_[last];
            running_[index]->row_ = static_cast<int32>(index);
        }

        (void)running_.TryRemoveAt(last);
        FinishInstance(instance);
    }

    return Result<void>::Success();
}

bool PlumeSystemBatch::InstanceFinished(const PlumeSystemInstance& instance) noexcept {
    if (instance.actual_ == PlumeExecutionState::Complete ||
        instance.actual_ == PlumeExecutionState::Disabled) {
        return true;
    }

    // 이미터가 모두 Complete·Disabled여도 끝난다(UE FNiagaraSystemInstance::HandleCompletion —
    // 이미터 없는 인스턴스도 끝난다).
    for (const UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        if (!emitter->IsComplete()) {
            return false;
        }
    }

    return true;
}

void PlumeSystemBatch::FinishInstance(PlumeSystemInstance& instance) noexcept {
    // UE Complete(): 실제·요청 상태를 Complete로(실제 Disabled는 그대로), 이미터는 강제 완료.
    instance.SetActualExecutionState(PlumeExecutionState::Complete);
    instance.requested_ = PlumeExecutionState::Complete;
    for (UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        emitter->HandleCompletion();
    }

    instance.state_ = PlumeSystemInstanceState::None;
    instance.row_ = -1;
}

void PlumeSystemBatch::Disable(StringView reason, ErrorCode error) noexcept {
    if (disabled_) {
        return;
    }

    disabled_ = true;
    Log::Warning(LogPlume, "System batch disabled: {Reason} ({Error})", reason,
                 StringView(ErrorCodeName(error)));
    // 완료 처리와 같은 마무리다: 실제 Disabled, 요청 Complete, 이미터 강제 완료, 행 비움.
    for (PlumeSystemInstance* instance : running_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance);
    }

    for (PlumeSystemInstance* instance : pending_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance);
    }

    running_.Clear();
    pending_.Clear();
    if (auto reset = instanceData_.ResetBuffers(); !reset) {
        platform::Fatal("Plume system batch could not clear its instance rows");
    }
}

bool PlumeSystemBatch::IsDisabled() const noexcept {
    return disabled_;
}

uint32 PlumeSystemBatch::TickCount() const noexcept {
    return tickCount_;
}

usize PlumeSystemBatch::RunningCount() const noexcept {
    return running_.Size();
}

PlumeSystemInstance* PlumeSystemBatch::Running(usize row) const noexcept {
    return running_[row];
}

usize PlumeSystemBatch::PendingCount() const noexcept {
    return pending_.Size();
}

const ParticleSet& PlumeSystemBatch::InstanceData() const noexcept {
    return instanceData_;
}

const PlumeCompiledSystemData& PlumeSystemBatch::Compiled() const noexcept {
    return *compiled_;
}

} // namespace rocks
