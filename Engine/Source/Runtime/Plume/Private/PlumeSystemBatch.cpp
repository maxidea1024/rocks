#include "PlumeAllocator.h"
#include "PlumeEmitterBoundsInputs.h"
#include "PlumeLog.h"
#include "PlumePortChecks.h"
#include "PlumeProgramChecks.h"
#include "PlumeSimUserChecks.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/Atomics.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeControlColumns.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSimSeeds.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeVm/PlumeVmExecution.h>

namespace rocks {
namespace {

// 인스턴스 tick 표지의 고유 시작점이다(상위 32 bit — 여러 World가 다른 스레드에서 만들 수 있어
// atomic). 0은 "본 적 없음"으로 남긴다.
constinit uint64 PlumeInstanceSerialBaseCounter = 0;

uint64 NextPlumeInstanceTickSerialBase() noexcept {
    const uint64 previous = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
        &PlumeInstanceSerialBaseCounter, 1);
    return (previous + 1) << 32;
}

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

// 시스템 스크립트 프로그램을 읽고 묶음 계약(데이터셋 수·uniform 수·열·외부 함수 선언)을 본다.
Result<void> LoadSystemProgram(const PlumeCompiledSystemData& data,
                               const PlumeCompiledScriptData& script,
                               PlumeVmProgram& out) noexcept {
    const PlumeDataSetLayout& instanceLayout = data.instanceLayout;
    PlumeVmLoadRejection rejection;
    if (auto loaded = PlumeVmProgram::Load(script.bytecode.View(), out, rejection); !loaded) {
        return Result<void>::Failure(loaded.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    // 외부 함수 선언은 컴파일 externals와 같아야 한다(09.10.5절 대조 — 결합이 번호로 묶는다).
    if (!detail::PlumeExternalsMatch(out, script, data)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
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

} // namespace

PlumeSystemBatch::PlumeSystemBatch() noexcept
    : name_(detail::PlumeAllocator()), tileResets_(detail::PlumeAllocator()),
      userNames_(detail::PlumeAllocator()), userTypes_(detail::PlumeAllocator()),
      userValues_(detail::PlumeAllocator()), userObjects_(detail::PlumeAllocator()),
      emitterSettings_(detail::PlumeAllocator()), emitterInitialStates_(detail::PlumeAllocator()),
      plans_(detail::PlumeAllocator()), spawnUniforms_(detail::PlumeAllocator()),
      updateUniforms_(detail::PlumeAllocator()), shortUniforms_(detail::PlumeAllocator()),
      emitterScripts_(detail::PlumeAllocator()), instances_(detail::PlumeAllocator()),
      running_(detail::PlumeAllocator()), pending_(detail::PlumeAllocator()),
      paused_(detail::PlumeAllocator()), pendingPaused_(detail::PlumeAllocator()),
      ports_(detail::PlumeAllocator()), portSources_(detail::PlumeAllocator()),
      spawnExternals_(detail::PlumeAllocator()), updateExternals_(detail::PlumeAllocator()),
      spawnPortCalls_(detail::PlumeAllocator()), updatePortCalls_(detail::PlumeAllocator()),
      portFailed_(detail::PlumeAllocator()), ownDeferred_(detail::PlumeAllocator()) {
}

PlumeSystemBatch::~PlumeSystemBatch() noexcept {
    // 알림 처리기 안에서 묶음을 없애면 지금 도는 처리기와 대기열이 사라진다(8.17.6절 — 계약 위반).
    if (dispatching_) {
        platform::Fatal("Plume system batch was destroyed inside its completion notification");
    }

    // 남은 인스턴스의 포트 데이터를 해제한다(9.10.4절 — 실행 객체는 묶음보다 오래 산다).
    for (UniquePtr<PlumeSystemInstance>& instance : instances_) {
        ReleaseInstancePorts(*instance);
    }
}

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
        settings.emitters.Size() != settings.compiled->emitters.Size() ||
        !settings.fixedBounds.IsWellFormed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    externalDeferred_ = settings.deferredCalls;
    // 시간 설정(08.20-Pu5fTimeAndDeterminism.ko.md 8.20.2·8.20.3절): 고정 틱은 유한(0 이하는
    // 받는다), warmup 수 0 이상·간격 유한.
    if ((settings.fixedTick.HasValue() && !math::IsFinite(settings.fixedTick.Value())) ||
        settings.warmupTickCount < 0 || !math::IsFinite(settings.warmupTickDelta)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumeEmitterSimSettings& emitter : settings.emitters) {
        if (!emitter.fixedBounds.IsWellFormed()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // User 선언의 객체 칸이 타입 등급과 맞아야 한다(PU7d3a — 적재·할당 전에 본다).
    for (const PlumeSimUserParameter& user : settings.userParameters) {
        if (!PlumeSimUserDefaultValid(user)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 실행 순서는 켜진 이미터의 순열이다(읽기가 확인한다 — 손으로 만든 결과도 같은 계약).
    const PlumeCompiledSystemData& order = *settings.compiled;
    usize enabled = 0;
    for (const PlumeCompiledEmitterData& emitter : order.emitters) {
        enabled += emitter.enabled ? 1 : 0;
    }

    bool permutation = order.emitterOrder.Size() == enabled;
    for (usize index = 0; permutation && index < order.emitterOrder.Size(); ++index) {
        const int32 slot = order.emitterOrder[index];
        permutation = slot >= 0 && static_cast<usize>(slot) < order.emitters.Size() &&
                      order.emitters[static_cast<usize>(slot)].enabled;
        for (usize earlier = 0; permutation && earlier < index; ++earlier) {
            permutation = order.emitterOrder[earlier] != slot;
        }
    }

    if (!permutation) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    compiled_ = settings.compiled;
    determinism_ = settings.determinism;
    randomSeed_ = settings.randomSeed;
    supportLargeWorld_ = settings.supportLargeWorld;
    lwcTileUpdateMode_ = settings.lwcTileUpdateMode;
    initialOwnerVelocityFromActor_ = settings.initialOwnerVelocityFromActor;
    systemFixedBounds_ = settings.fixedBounds;
    fixedTick_ = settings.fixedTick;
    warmupTickCount_ = settings.warmupTickCount;
    warmupTickDelta_ = settings.warmupTickDelta;
    tickGroup_ = settings.tickGroup;
    if (auto named = name_.TryAssign(settings.name); !named) {
        return named;
    }

    if (auto scripts = InitializeSystemScripts(); !scripts) {
        return scripts;
    }

    // 포트 테이블·시스템 스크립트 결합(9.10.3·9.10.5절 — 시스템 프로그램을 읽은 뒤).
    if (auto ports = InitializePorts(settings.ports); !ports) {
        return ports;
    }

    const PlumeCompiledSystemData& data = *compiled_;
    for (usize index = 0; index < settings.emitters.Size(); ++index) {
        const PlumeEmitterSimSettings& emitter = settings.emitters[index];
        const PlumeCompiledEmitterData& compiledEmitter = data.emitters[index];
        // UE MaxDeltaTime은 켜진 이미터(실행 때 Disabled되는 GPU 이미터 포함)가 있으면 둔다.
        hasEnabledEmitter_ = hasEnabledEmitter_ || compiledEmitter.enabled;
        PlumeExecutionState state = PlumeExecutionState::Active;
        if (!compiledEmitter.enabled) {
            state = PlumeExecutionState::Disabled;
        } else if ((emitter.simTarget != PlumeSimTarget::Cpu) != compiledEmitter.hasGpuKernel) {
            // 설정 simTarget과 컴파일 GPU kernel이 어긋난다(08.27.4절 — 보간 생성 어긋남과 같은
            // 규칙).
            state = PlumeExecutionState::Disabled;
            Log::Warning(LogPlume,
                         "Emitter {Name} simulation target does not match its compiled GPU "
                         "kernel; the emitter is disabled",
                         compiledEmitter.name.View());
        } else if (emitter.simTarget != PlumeSimTarget::Cpu) {
            state = PlumeExecutionState::Disabled;
            Log::Warning(LogPlume,
                         "Emitter {Name} uses GPU simulation, which is not supported yet; the "
                         "emitter is disabled",
                         compiledEmitter.name.View());
        } else if ((emitter.interpolatedSpawn != PlumeInterpolatedSpawnMode::NoInterpolation) !=
                   (compiledEmitter.particleSpawn.role ==
                    PlumeScriptRole::ParticleSpawnInterpolated)) {
            // 보간 생성 설정과 컴파일 생성 역할이 다르다(08.18.4절 — 모드 둘의 차이는 컴파일
            // 결과에 있고 런타임은 같다).
            state = PlumeExecutionState::Disabled;
            Log::Warning(LogPlume,
                         "Emitter {Name} interpolated spawn setting does not match its compiled "
                         "spawn script; it is disabled",
                         compiledEmitter.name.View());
        }

        if (auto pushed = emitterSettings_.TryPushBack(emitter); !pushed) {
            return pushed;
        }

        // 계산기 서술은 만드는 동안만 유효하다(이미터 스크립트가 열 번호로 풀어 둔다).
        emitterSettings_[index].boundsCalculators = {};

        if (auto pushed = emitterInitialStates_.TryPushBack(state); !pushed) {
            return pushed;
        }

        // 입자 스크립트는 Active로 시작하는 이미터만 읽는다(꺼짐·GPU·보간 불일치는 돌지 않는다).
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

        if (auto pushed = userObjects_.TryPushBack(user.object); !pushed) {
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

Result<void> PlumeSystemBatch::InitializeSystemScripts() noexcept {
    const PlumeCompiledSystemData& data = *compiled_;
    if (auto loaded = LoadSystemProgram(data, data.systemSpawn, spawnProgram_); !loaded) {
        return loaded;
    }

    if (auto loaded = LoadSystemProgram(data, data.systemUpdate, updateProgram_); !loaded) {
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

    if (auto initialized = pausedData_.Init(data.instanceLayout); !initialized) {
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
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::InitializeUsers(PlumeSystemInstance& instance) noexcept {
    PlumeParameterStore& users = instance.users_;
    for (usize index = 0; index < userNames_.Size(); ++index) {
        auto added = users.AddParameter(userNames_[index].View(), userTypes_[index]);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (!userObjects_[index].IsNull()) {
            if (auto set = users.SetObject(userNames_[index].View(), userObjects_[index]); !set) {
                return set;
            }

            continue;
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

PlumeScriptInputSources PlumeSystemBatch::InstanceSources(PlumeSystemInstance& instance,
                                                          const PlumeEngineFrame& frame,
                                                          Span<const int32> userIndices,
                                                          Span<uint8> userWarnings) noexcept {
    PlumeScriptInputSources sources;
    sources.frame = &frame;
    sources.previousFrame = &instance.PreviousFrame();
    sources.users = &instance.Users();
    sources.userIndices = userIndices;
    sources.userWarnings = userWarnings;
    instance.RefreshCollectionSources();
    sources.collections = instance.collectionSources_.View();
    sources.collectionReads = instance.collectionReads_.View();
    sources.tileOrigin = instance.users_.LwcTileOrigin();
    return sources;
}

Result<void> PlumeSystemBatch::BindInstanceCollections(
    PlumeSystemInstance& instance, Span<const SharedPtr<PlumeCollectionStore>> stores) noexcept {
    // 실행 데이터가 주는 기본값은 없다 — 수가 다르면(빔 포함) 묶지 않는다(조용한 0 금지).
    if (stores.Size() != compiled_->collections.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<PlumeCollectionRead> reads(detail::PlumeAllocator());
    if (auto resolved = PlumeResolveCollectionReads(*compiled_, stores, name_.View(), reads);
        !resolved) {
        return resolved;
    }

    Array<SharedPtr<PlumeCollectionStore>> held(detail::PlumeAllocator());
    Array<PlumeCollectionSnapshot> snapshots(detail::PlumeAllocator());
    Array<PlumeCollectionSource> sources(detail::PlumeAllocator());
    if (auto reserved = held.TryReserve(stores.Size()); !reserved) {
        return reserved;
    }

    if (auto resized = sources.TryResize(stores.Size()); !resized) {
        return resized;
    }

    for (const SharedPtr<PlumeCollectionStore>& store : stores) {
        (void)held.TryPushBack(store); // 위에서 자리를 잡았다
        auto added = snapshots.TryEmplaceBack(detail::PlumeAllocator());
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        // 묶을 때 값(PUD543): 반영 전 Set이 있으면 그 값으로 돈다(다음 반영까지).
        if (store->IsDirty()) {
            PlumeCollectionSnapshot& snapshot = *added.Value();
            const Span<const uint8> written = store->Written();
            if (auto resized = snapshot.bytes.TryResize(written.Size()); !resized) {
                return resized;
            }

            if (!written.IsEmpty()) {
                platform::MemoryCopy(snapshot.bytes.Data(), written.Data(), written.Size());
            }

            snapshot.revision = store->Revision();
            snapshot.active = true;
        }
    }

    // 옛 저장소는 이 함수가 끝날 때까지 쥐고 있다: 포트 해제가 옛 저장소의 실행 객체(초기화
    // 기록)로 한다(12.12.8절).
    Array<SharedPtr<PlumeCollectionStore>> previous = Move(instance.collections_);
    instance.collections_ = Move(held);
    instance.collectionReads_ = Move(reads);
    instance.collectionSnapshots_ = Move(snapshots);
    instance.collectionSources_ = Move(sources);

    // 포트 실행 객체가 바뀐 Collection 근원만 User 포트 ValuesOnly 규칙으로 맞춘다(PUD540 — 값만
    // 바뀌었으면 재설정 없음). AddInstance의 첫 묶기는 포트 칸 전이라 아무것도 하지 않는다.
    CollectCollectionPorts(instance);
    Result<void> applied = ApplyPortChange(instance, PlumeUserPortChange::ValuesOnly);
    previous.Clear();
    return applied;
}

Result<PlumeSystemInstance*>
PlumeSystemBatch::AddInstance(const PlumeInstanceSimSettings& instanceSettings,
                              RandomStream& stream) noexcept {
    using InstanceResult = Result<PlumeSystemInstance*>;
    // solo 묶음은 호스트가 옮겨 오는 인스턴스만 갖는다(8.20.3절).
    if (disabled_ || home_ != nullptr) {
        return InstanceResult::Failure(ErrorCode::WrongContext);
    }

    auto made = UniquePtr<PlumeSystemInstance>::TryMake(detail::PlumeAllocator());
    if (!made) {
        return InstanceResult::Failure(made.Error());
    }

    PlumeSystemInstance& instance = *made.Value();
    instance.batch_ = this;
    instance.stream_ = &stream;
    instance.randomSeedOffset_ = instanceSettings.randomSeedOffset;
    instance.systemAsset_ = instanceSettings.systemAsset;
    instance.owner_ = instanceSettings.owner;
    instance.ownerTag_ = instanceSettings.ownerTag;
    instance.tickSerial_ = NextPlumeInstanceTickSerialBase();
    if (auto users = InitializeUsers(instance); !users) {
        return InstanceResult::Failure(users.Error());
    }

    if (auto bound = BindInstanceCollections(instance, instanceSettings.collections); !bound) {
        return InstanceResult::Failure(bound.Error());
    }

    // User 포트 실행 객체·포트 데이터 블록·결합 칸(9.10.3절).
    if (auto ports = PrepareInstancePorts(instance, instanceSettings.userPorts); !ports) {
        return InstanceResult::Failure(ports.Error());
    }

    // 실행 중 이미터 고정 경계 두 칸(무효 — 8.19.4·9.12.4절). 크기는 여기서 한 번 정한다(포트가
    // 실행 칸 주소를 쥔다). API 칸은 ReInit이 이미터를 새로 만들어도 남는다.
    if (auto resized = instance.emitterFixedBounds_.TryResize(compiled_->emitters.Size());
        !resized) {
        return InstanceResult::Failure(resized.Error());
    }

    if (auto resized = instance.emitterRuntimeFixedBounds_.TryResize(compiled_->emitters.Size());
        !resized) {
        return InstanceResult::Failure(resized.Error());
    }

    // 처음 변환·User 값·warmup override는 활성 전에 둔다(PUD153 — 첫 warmup이 그 값으로 돈다).
    if (auto applied = ApplyInstanceSettings(instance, instanceSettings); !applied) {
        return InstanceResult::Failure(applied.Error());
    }

    if (auto reserved = instances_.TryReserve(instances_.Size() + 1); !reserved) {
        return InstanceResult::Failure(reserved.Error());
    }

    // UE Init → Reset(ReInit): 처음 활성이다. 실패하면 인스턴스를 만들지 않는다.
    PlumeSystemInstance* result = made.Value().Get();
    (void)instances_.TryPushBack(Move(made.Value())); // 위에서 자리를 잡았다
    if (auto activated = ActivateInstance(*result, PlumeResetMode::ReInit); !activated) {
        // warmup이 옮기다 실패하면 인스턴스가 다른 묶음(solo)이나 다른 자리에 있을 수
        // 있다(8.20.3절).
        (void)result->batch_->RemoveInstance(result);
        return InstanceResult::Failure(activated.Error());
    }

    return InstanceResult::Success(result);
}

Result<void> PlumeSystemBatch::BuildEmitters(PlumeSystemInstance& instance) noexcept {
    // UE ReInitInternal → InitEmitters: 옛 이미터를 없애고(할당 추정 Forget) 컴파일 결과로 새로
    // 만든다(처음 실행 상태·입자 없음·생성 요청 0).
    instance.emitters_.Clear();
    const usize emitterCount = compiled_->emitters.Size();
    // 새 이미터의 실행 고정 경계는 API 값이다(UE 새 이미터 인스턴스 + 컴포넌트가 override를 다시
    // 넣음 — VM SetFixedBounds 값은 여기서 사라진다, 9.12.4절). 크기는 AddInstance가 정했다.
    for (usize index = 0; index < emitterCount; ++index) {
        instance.emitterRuntimeFixedBounds_[index] = instance.emitterFixedBounds_[index];
    }
    if (auto resized = instance.emitterFrames_.TryResize(emitterCount); !resized) {
        return resized;
    }

    if (auto resized = instance.previousEmitterFrames_.TryResize(emitterCount); !resized) {
        return resized;
    }

    if (auto reserved = instance.emitters_.TryReserve(emitterCount); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < emitterCount; ++index) {
        auto emitter = UniquePtr<PlumeEmitterInstance>::TryMake(detail::PlumeAllocator());
        if (!emitter) {
            return Result<void>::Failure(emitter.Error());
        }

        const PlumeEmitterSimSettings& settings = emitterSettings_[index];
        emitter.Value()->InitializeState(emitterInitialStates_[index]);
        if (auto reset =
                emitter.Value()->ResetSpawnRequests(compiled_->emitters[index].spawnInfos.Size());
            !reset) {
            return reset;
        }

        if (const PlumeEmitterScripts* scripts = EmitterScripts(index); scripts != nullptr) {
            if (auto particles = emitter.Value()->InitializeParticles(*scripts); !particles) {
                return particles;
            }
        }

        PlumeEngineEmitterFrame& frame = emitter.Value()->MutableFrame();
        frame.id = static_cast<int32>(index);
        frame.randomSeed = PlumeSeedWithOffset(settings.randomSeed, instance.randomSeedOffset_);
        frame.localSpace = settings.localSpace;
        frame.determinism = settings.determinism;
        (void)instance.emitters_.TryPushBack(Move(emitter.Value())); // 위에서 자리를 잡았다
    }

    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::ActivateInstance(PlumeSystemInstance& instance,
                                                PlumeResetMode mode) noexcept {
    Result<void> reset = ResetInstance(instance, mode);
    DispatchNotifications();
    return reset;
}

Result<void> PlumeSystemBatch::ResetInstance(PlumeSystemInstance& instance,
                                             PlumeResetMode mode) noexcept {
    // UE Activate → Reset(mode) — 8.17.4절. 알림 안에서 지운 인스턴스는 다시 쓸 수 없다.
    if (instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (mode == PlumeResetMode::None) {
        return Result<void>::Success();
    }

    if (disabled_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // warmup(UE Reset 끝 — 8.20.3절): solo 묶음은 무엇이든 바꾸기 전에 만든다. 호스트 없는 묶음은
    // solo를 만들 수 없으므로 거절한다(아무것도 바꾸지 않는다).
    int32 warmupTicks = 0;
    float warmupDelta = 0.0f;
    const bool warmup = ResolveWarmup(instance, warmupTicks, warmupDelta);
    PlumeSystemBatch* prepared = nullptr;
    if (warmup) {
        if (host_ == nullptr) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        // 전진 인자(호스트 설정)도 재설정 전에 본다(뒤에서 실패하면 시드를 이미 뽑았다).
        if (!PlumeBatchTickArgsValid(
                host_->MakeTickArgs(warmupDelta, host_->time_, host_->realTime_))) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!instance.IsSolo()) {
            auto made = host_->MakeSolo(*this);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            prepared = made.Value();
        }
    }

    Result<void> reset = ResetInstanceCore(instance, mode);
    if (!reset || !warmup || instance.state_ != PlumeSystemInstanceState::PendingSpawn) {
        if (prepared != nullptr) {
            host_->DiscardSolo(prepared);
        }

        return reset;
    }

    // 내부 전진 뒤 나이 0·tick 수 0이다(전진이 둔다 — 처리기가 지운 인스턴스는 전진이 없앤다).
    return host_->AdvanceInternal(instance, warmupTicks, warmupDelta, prepared, true);
}

Result<void> PlumeSystemBatch::ResetInstanceCore(PlumeSystemInstance& instance,
                                                 PlumeResetMode mode) noexcept {
    if (auto reserved = pending_.TryReserve(pending_.Size() + 1); !reserved) {
        return reserved;
    }

    const usize emitterCount = compiled_->emitters.Size();
    Array<int32> seeds(detail::PlumeAllocator());
    if (auto resized = seeds.TryResize(emitterCount); !resized) {
        return resized;
    }

    if (!LeaveLists(instance)) {
        return Result<void>::Success(); // 행 지우기 실패 — 묶음 Disabled로 알렸다
    }

    // 알리기 전에 다시 활성하면 그 알림은 빠진다(UE에서도 그 프레임에 완료되지 않는다).
    CancelNotification(instance);
    // 결합 재설정(UE Reset의 bBindParams — Complete·Disabled였거나 ResetSystem이 아님)은 이전 엔진
    // 값을 무효로 둔다(ResetParameters — 첫 프레임 이전 = 지금, 08.18.4절).
    const bool bindReset = mode != PlumeResetMode::ResetSystem ||
                           instance.actual_ == PlumeExecutionState::Complete ||
                           instance.actual_ == PlumeExecutionState::Disabled;
    // 결합 재설정은 포트 데이터를 먼저 해제한다(옛 이미터가 살아 있을 때, BuildEmitters가 실패해도
    // 블록이 남지 않게 — 9.10.4절).
    if (bindReset) {
        ReleaseInstancePorts(instance);
    }
    if (instance.actual_ == PlumeExecutionState::Disabled) {
        mode = PlumeResetMode::ReInit;
    }

    instance.age_ = 0.0f;
    instance.tickCount_ = 0;
    bool hasActiveEmitters = false;
    if (mode == PlumeResetMode::ReInit) {
        // 상태 규칙을 건너뛴다(UE ReInitInternal — Disabled도 푼다).
        instance.actual_ = PlumeExecutionState::Inactive;
        instance.requested_ = PlumeExecutionState::Inactive;
        if (auto built = BuildEmitters(instance); !built) {
            instance.emitters_.Clear();
            instance.actual_ = PlumeExecutionState::Disabled;
            instance.requested_ = PlumeExecutionState::Disabled;
            return built;
        }

        for (const UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
            hasActiveEmitters = hasActiveEmitters || !emitter->IsComplete();
        }

        // 활성화 경계는 ReInit 때만 정한다(UE InitEmitters — ResetAll·ResetSystem은 지난 값).
        instance.localBounds_ = InitialBounds();
    } else {
        // ResetSimulation은 Disabled 아닌 이미터를 Active로 둔다.
        for (const UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
            hasActiveEmitters =
                hasActiveEmitters || emitter->ExecutionState() != PlumeExecutionState::Disabled;
        }
    }

    // 시드: 이미터 slot 차례로 한 번씩(PUD139), 그다음 인스턴스 시드(8.16.4절).
    PlumeSystemSimSettings settings;
    settings.compiled = compiled_;
    settings.determinism = determinism_;
    settings.randomSeed = randomSeed_;
    settings.emitters = emitterSettings_.View();
    instance.randomSeed_ =
        PlumeDrawInstanceSeeds(settings, *instance.stream_, seeds.View(), hasActiveEmitters);
    for (usize index = 0; index < emitterCount; ++index) {
        PlumeEmitterInstance& emitter = *instance.emitters_[index];
        if (mode == PlumeResetMode::ReInit) {
            emitter.MutableFrame().instanceSeed = seeds[index];
        } else {
            emitter.ResetSimulation(mode == PlumeResetMode::ResetAll, seeds[index]);
            // 이미터 시드는 재설정마다 지금 시드 offset으로 다시 정한다(UE ResetSimulation — 꺼진
            // 이미터는 건너뛴다, 8.22.2절 SetRandomSeedOffset).
            if (emitter.ExecutionState() != PlumeExecutionState::Disabled) {
                emitter.MutableFrame().randomSeed = PlumeSeedWithOffset(
                    emitterSettings_[index].randomSeed, instance.randomSeedOffset_);
            }
        }
    }

    if (bindReset) {
        instance.previousValid_ = false;
    }

    // tile은 다음 모으기에서 정한다(PUD147 — 활성 뒤 SetTransform이 와도 첫 모으기가 정한다).
    instance.tilePending_ = true;

    instance.SetRequestedRaw(PlumeExecutionState::Active);
    if (hasActiveEmitters) {
        instance.SetActualExecutionState(PlumeExecutionState::Active);
        // 포트 데이터는 상태를 Active로 둔 뒤, 생성 대기에 넣기 전에 초기화한다(UE
        // SetActualExecutionState(Active) → InitDataInterfaces → AddInstance, 9.10.4절). 실패면
        // 활성 뒤 완료로 끝낸다(재설정은 성공, 완료 알림도 간다 — UE Complete(true), PUD269).
        if (bindReset && !InitInstancePorts(instance)) {
            FinishInstance(instance, true);
            return Result<void>::Success();
        }

        SetInstanceState(instance, PlumeSystemInstanceState::PendingSpawn);
        (void)pending_.TryPushBack(&instance); // 위에서 자리를 잡았다
    } else {
        // UE Reset → Complete(true): 돌 이미터가 없다.
        instance.SetActualExecutionState(PlumeExecutionState::Complete);
        FinishInstance(instance, true);
    }

    return Result<void>::Success();
}

void PlumeSystemBatch::DeactivateInstance(PlumeSystemInstance& instance, bool immediate) noexcept {
    // UE Deactivate — 8.17.5절.
    if (disabled_ || instance.removed_) {
        return;
    }

    if (!immediate) {
        instance.SetRequestedRaw(PlumeExecutionState::Inactive);
        return;
    }

    if (instance.IsComplete()) {
        return;
    }

    if (LeaveLists(instance)) {
        FinishInstance(instance, true);
    }

    DispatchNotifications();
}

void PlumeSystemBatch::RequestInstanceState(PlumeSystemInstance& instance,
                                            PlumeExecutionState state) noexcept {
    // UE SetRequestedExecutionState — 8.17.3절.
    if (disabled_ || instance.removed_ || instance.requested_ == state ||
        instance.requested_ == PlumeExecutionState::Disabled) {
        return;
    }

    if (state != PlumeExecutionState::Disabled) {
        instance.requested_ = state;
        return;
    }

    // UE Cleanup: 곧바로 빼고 알리지 않는다. 이미터 객체는 남겨 입자를 비운다(PUD138).
    if (!LeaveLists(instance)) {
        DispatchNotifications(); // 행 지우기 실패 — 묶음 Disabled로 알렸다
        return;
    }

    // 아직 알리지 않은 완료 알림도 빠진다(UE Cleanup은 그 프레임 완료 전에 인스턴스를 뺀다).
    CancelNotification(instance);
    // UE Cleanup도 DI 인스턴스 데이터를 해제한다(9.10.4절).
    ReleaseInstancePorts(instance);
    instance.actual_ = PlumeExecutionState::Disabled;
    instance.requested_ = PlumeExecutionState::Disabled;
    for (UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        emitter->DisableAndClear();
    }

    DispatchNotifications();
}

Result<PlumeSystemInstance*>
PlumeSystemBatch::AddInstance(const PlumeInstanceSimSettings& instanceSettings) noexcept {
    if (hostRandom_ == nullptr) {
        return Result<PlumeSystemInstance*>::Failure(ErrorCode::WrongContext);
    }

    return AddInstance(instanceSettings, *hostRandom_);
}

PlumeSystemInstance* PlumeSystemBatch::RemoveListRow(Array<PlumeSystemInstance*>& rows,
                                                     usize index) noexcept {
    const usize last = rows.Size() - 1;
    PlumeSystemInstance* leaving = rows[index];
    if (index != last) {
        rows[index] = rows[last];
        rows[index]->row_ = static_cast<int32>(index);
    }

    (void)rows.TryRemoveAt(last);
    return leaving;
}

void PlumeSystemBatch::RemoveFromList(Array<PlumeSystemInstance*>& list,
                                      const PlumeSystemInstance& instance) noexcept {
    // UE RemoveFromInstanceList(RemoveAtSwap): 마지막 원소가 그 자리로 온다(대기 목록의 생성 차례가
    // 바뀐다 — 8.17.2절).
    for (usize index = 0; index < list.Size(); ++index) {
        if (list[index] == &instance) {
            list[index] = list[list.Size() - 1];
            (void)list.TryRemoveAt(list.Size() - 1);
            return;
        }
    }
}

Result<void> PlumeSystemBatch::RemoveRunningRow(usize index,
                                                PlumeSystemInstanceState next) noexcept {
    if (auto removed = instanceData_.RemoveRowSwap(static_cast<int32>(index)); !removed) {
        return removed;
    }

    PlumeSystemInstance* leaving = RemoveListRow(running_, index);
    SetInstanceState(*leaving, next);
    leaving->row_ = -1;
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::RemovePausedRow(usize index,
                                               PlumeSystemInstanceState next) noexcept {
    if (auto removed = pausedData_.RemoveRowSwap(static_cast<int32>(index)); !removed) {
        return removed;
    }

    PlumeSystemInstance* leaving = RemoveListRow(paused_, index);
    SetInstanceState(*leaving, next);
    leaving->row_ = -1;
    return Result<void>::Success();
}

Result<void> PlumeSystemBatch::PauseInstance(PlumeSystemInstance& instance, bool paused) noexcept {
    // UE SetPaused → PauseInstance·UnpauseInstance — 8.17.7절.
    using State = PlumeSystemInstanceState;
    if (instance.removed_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (disabled_ || paused == instance.IsPaused() || instance.state_ == State::None) {
        return Result<void>::Success();
    }

    if (instance.state_ == State::PendingSpawn || instance.state_ == State::PendingSpawnPaused) {
        Array<PlumeSystemInstance*>& from = paused ? pending_ : pendingPaused_;
        Array<PlumeSystemInstance*>& to = paused ? pendingPaused_ : pending_;
        if (auto reserved = to.TryReserve(to.Size() + 1); !reserved) {
            return reserved;
        }

        RemoveFromList(from, instance);
        (void)to.TryPushBack(&instance); // 위에서 자리를 잡았다
        SetInstanceState(instance, paused ? State::PendingSpawnPaused : State::PendingSpawn);
        return Result<void>::Success();
    }

    // Running ↔ Paused: 행을 다른 셋 끝에 붙인 뒤 원래 셋에서 바꿔 지운다(UE TransferInstance).
    ParticleSet& fromData = paused ? instanceData_ : pausedData_;
    ParticleSet& toData = paused ? pausedData_ : instanceData_;
    Array<PlumeSystemInstance*>& to = paused ? paused_ : running_;
    if (auto reserved = to.TryReserve(to.Size() + 1); !reserved) {
        return reserved;
    }

    auto appended = toData.AppendRow(*fromData.CurrentData(), instance.row_);
    if (!appended) {
        return Result<void>::Failure(appended.Error());
    }

    const usize row = static_cast<usize>(instance.row_);
    const State next = paused ? State::Paused : State::Running;
    auto removed = paused ? RemoveRunningRow(row, next) : RemovePausedRow(row, next);
    if (!removed) {
        // 붙인 행은 Disable이 두 셋을 비울 때 같이 사라진다.
        Disable("could not move an instance row", removed.Error());
        DispatchNotifications();
        return Result<void>::Success();
    }

    instance.row_ = appended.Value();
    (void)to.TryPushBack(&instance); // 위에서 자리를 잡았다
    return Result<void>::Success();
}

bool PlumeSystemBatch::LeaveLists(PlumeSystemInstance& instance) noexcept {
    // UE RemoveInstance → SetInstanceState(None) — 8.17.2절.
    if (instance.state_ == PlumeSystemInstanceState::Running) {
        if (auto removed = RemoveRunningRow(static_cast<usize>(instance.row_)); !removed) {
            Disable("could not remove an instance row", removed.Error());
            return false;
        }
    } else if (instance.state_ == PlumeSystemInstanceState::Paused) {
        if (auto removed = RemovePausedRow(static_cast<usize>(instance.row_)); !removed) {
            Disable("could not remove an instance row", removed.Error());
            return false;
        }
    } else if (instance.state_ == PlumeSystemInstanceState::PendingSpawn ||
               instance.state_ == PlumeSystemInstanceState::PendingSpawnPaused) {
        Array<PlumeSystemInstance*>& list =
            instance.state_ == PlumeSystemInstanceState::PendingSpawn ? pending_ : pendingPaused_;
        RemoveFromList(list, instance);
        SetInstanceState(instance, PlumeSystemInstanceState::None);
    }

    return true;
}

Result<void> PlumeSystemBatch::RemoveInstance(PlumeSystemInstance* instance) noexcept {
    usize owned = instances_.Size();
    for (usize index = 0; index < instances_.Size(); ++index) {
        if (instances_[index].Get() == instance && !instance->removed_) {
            owned = index;
            break;
        }
    }

    if (instance == nullptr || owned == instances_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 행 지우기가 실패하면 묶음이 Disabled가 되어 모든 인스턴스를 마무리한다(8.17.8절 — 그래도
    // 이 인스턴스는 지운다). 그 마무리가 이 인스턴스 알림을 넣을 수 있으므로 알림 취소는 그 뒤다.
    (void)LeaveLists(*instance);
    // 지운 인스턴스는 알리지 않는다(UE 컴포넌트 소멸은 delegate를 먼저 푼다).
    CancelNotification(*instance);
    // 포트 데이터는 소멸을 미뤄도 지금 해제한다(부르는 쪽이 제거 뒤 실행 객체를 놓는다 — 9.10.4절).
    ReleaseInstancePorts(*instance);
    if (dispatching_ || frameDepth_ > 0 || instance->pinned_ > 0) {
        // 알림 중이면 지금 도는 delegate를 지우지 않게, TickFrame 도중이면 그 프레임이 쥔 포인터가
        // 남게, 전진·처리기가 붙잡고 있으면 그 끝까지 객체 소멸을 미룬다(8.20.3절).
        instance->removed_ = true;
        ++removedCount_;
        return Result<void>::Success();
    }

    auto removed = instances_.TryRemoveAtSwap(owned);
    DispatchNotifications(); // 묶음 Disabled가 넣은 다른 인스턴스 알림
    return removed;
}

void PlumeSystemBatch::FinishInstance(PlumeSystemInstance& instance, bool external) noexcept {
    // UE Complete(external) — 8.17.6절(목록에서는 이미 뺐다): 실제·요청 상태 Complete(Disabled면
    // 그대로), 포트 데이터 해제(UE Complete가 DestroyDataInterfaceInstanceData — 9.10.4절), 이미터
    // 강제 완료, 알림 표시가 켜져 있으면 끄고 대기열에 넣는다.
    ReleaseInstancePorts(instance);
    instance.SetActualExecutionState(PlumeExecutionState::Complete);
    instance.SetRequestedRaw(PlumeExecutionState::Complete);
    for (UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        emitter->HandleCompletion();
    }

    if (instance.state_ != PlumeSystemInstanceState::None) {
        SetInstanceState(instance, PlumeSystemInstanceState::None);
    }

    instance.row_ = -1;
    if (!instance.notifyOnCompletion_) {
        return;
    }

    instance.notifyOnCompletion_ = false;
    instance.notifyExternal_ = external;
    QueueNotification(instance);
}

void PlumeSystemBatch::CancelNotification(PlumeSystemInstance& instance) noexcept {
    if (!instance.notifyQueued_) {
        return;
    }

    if (instance.notifyPrevious_ != nullptr) {
        instance.notifyPrevious_->notifyNext_ = instance.notifyNext_;
    } else {
        notifyHead_ = instance.notifyNext_;
    }

    if (instance.notifyNext_ != nullptr) {
        instance.notifyNext_->notifyPrevious_ = instance.notifyPrevious_;
    } else {
        notifyTail_ = instance.notifyPrevious_;
    }

    instance.notifyQueued_ = false;
    instance.notifyPrevious_ = nullptr;
    instance.notifyNext_ = nullptr;
}

void PlumeSystemBatch::DispatchNotifications() noexcept {
    // 알림 대기열(PUD140): 생긴 차례로 알린다. 알림 안 API가 넣은 알림은 이 반복이 이어서 알린다.
    // TickFrame 도중(tile 재설정 warmup의 처리기가 부른 API)이면 TickStep 끝 알림으로 미룬다
    // (8.17.6절 — 알림은 Tick이 상태를 다 바꾼 뒤).
    if (dispatching_ || frameDepth_ > 0) {
        return;
    }

    dispatching_ = true;
    for (;;) {
        // 자기 처리기가 도는 인스턴스의 알림(처리기 안 warmup이 낸 것)은 처리기가 끝날 때까지
        // 대기열에 둔다(PUD150 — 같은 처리기를 겹쳐 부르지 않는다).
        PlumeSystemInstance* next = notifyHead_;
        while (next != nullptr && next->handlerRunning_) {
            next = next->notifyNext_;
        }

        if (next == nullptr) {
            break;
        }

        PlumeSystemInstance& instance = *next;
        CancelNotification(instance);
        if (!instance.completionHandler_.IsBound()) {
            continue;
        }

        // 처리기가 자기 처리기를 바꿔도 지금 도는 delegate가 지워지지 않게 옮겨 부른다. 처리기
        // 동안 인스턴스를 붙잡는다(처리기 안 warmup이 다른 묶음에서 인스턴스를 지워도 남는다).
        PlumeCompletionHandler handler = Move(instance.completionHandler_);
        instance.handlerChanged_ = false;
        instance.handlerRunning_ = true;
        ++instance.pinned_;
        handler.Execute(instance, instance.notifyExternal_);
        --instance.pinned_;
        instance.handlerRunning_ = false;
        if (!instance.removed_ && !instance.handlerChanged_) {
            instance.completionHandler_ = Move(handler);
        }

        // 처리기 안 warmup이 인스턴스를 다른 묶음에 둔 채 지웠으면 그 묶음이 없앤다(이 묶음 것은
        // 아래에서).
        if (instance.removed_ && instance.batch_ != this) {
            instance.batch_->DestroyRemovedInstances();
        }
    }

    dispatching_ = false;
    DestroyRemovedInstances();
}

void PlumeSystemBatch::SetInstanceState(PlumeSystemInstance& instance,
                                        PlumeSystemInstanceState state) noexcept {
    // 8.17.2절 전이 표다(일시정지 줄은 PU5c2가 쓴다).
    using State = PlumeSystemInstanceState;
    const State from = instance.state_;
    bool allowed = false;
    switch (from) {
    case State::None:
        allowed = state == State::PendingSpawn;
        break;
    case State::PendingSpawn:
        allowed =
            state == State::None || state == State::PendingSpawnPaused || state == State::Running;
        break;
    case State::PendingSpawnPaused:
        allowed = state == State::None || state == State::PendingSpawn;
        break;
    case State::Running:
        allowed = state == State::None || state == State::Paused;
        break;
    case State::Paused:
        allowed = state == State::None || state == State::Running;
        break;
    }

    if (!allowed) {
        platform::Fatal("Plume system instance state change is outside the transition table");
    }

    instance.state_ = state;
}

bool PlumeBatchTickArgsValid(const PlumeBatchTickArgs& args) noexcept {
    const auto nonNegative = [](float value) noexcept {
        return math::IsFinite(value) && value >= 0.0f;
    };

    return nonNegative(args.deltaTime) && nonNegative(args.worldDeltaTime) &&
           math::IsFinite(args.lwcTileRecache) && args.lwcMaxTilesBeforeReset >= 0 &&
           nonNegative(args.boundsDynamicSnap) && nonNegative(args.boundsDynamicExpand) &&
           nonNegative(args.boundsFixedExpand) && math::IsFinite(args.maxDeltaTimePerTick) &&
           args.maxDeltaTimePerTick > 0.0f && args.maxTickSubsteps >= 0 &&
           nonNegative(args.skipTickDeltaTime);
}

void PlumeSystemBatch::TickFrame(const PlumeBatchTickArgs& args) noexcept {
    ++frameDepth_;
    TickFrameBody(args);
    --frameDepth_;
}

void PlumeSystemBatch::TickFrameBody(const PlumeBatchTickArgs& args) noexcept {
    if (disabled_) {
        return;
    }

    // 표지는 줄지 않는다(겹친 프레임이 늘려도 이 프레임 값은 지역에 둔다). 0은 모은 적 없음이다.
    ++frameStamp_;
    if (frameStamp_ == 0) {
        ++frameStamp_;
    }

    const uint32 stamp = frameStamp_;
    const TickStepInfo step = step_;

    vmOptions_ = args.vmOptions;
    scheduler_ = args.scheduler;
    const int32 runningBefore = static_cast<int32>(running_.Size());
    if (runningBefore + static_cast<int32>(pending_.Size()) == 0) {
        return;
    }

    if (auto reserved = running_.TryReserve(running_.Size() + pending_.Size()); !reserved) {
        Disable("could not grow the instance list", reserved.Error());
        return;
    }

    for (PlumeSystemInstance* instance : running_) {
        if (auto gathered = GatherFrame(*instance, args, runningBefore, stamp); !gathered) {
            Disable("could not gather the instance owner values", gathered.Error());
            return;
        }
    }

    // tile 다시 정하기(8.19.3절 — Running 인스턴스만, 재설정한 인스턴스는 pending으로 옮겨 이번
    // 프레임에 다시 모은다). 그래서 수는 그 뒤에 센다.
    RecacheTiles(args);
    if (disabled_) {
        return;
    }

    // tile 재설정 warmup(같은 solo 묶음을 다시 tick할 수 있다)이 step 값을 바꿨으면 되돌린다.
    // warmup·그 처리기가 Running 목록에 붙인 인스턴스는 아직 이 프레임 값이 없으니 모은다(UE
    // Running 루프가 끝에 붙은 인스턴스까지 도는 것과 같다 — 8.20.3절).
    step_ = step;
    if (auto reserved = running_.TryReserve(running_.Size() + pending_.Size()); !reserved) {
        Disable("could not grow the instance list", reserved.Error());
        return;
    }

    for (usize index = 0; index < running_.Size(); ++index) {
        PlumeSystemInstance& instance = *running_[index];
        if (instance.gatherStamp_ == stamp) {
            continue;
        }

        if (auto gathered = GatherFrame(instance, args, runningBefore, stamp); !gathered) {
            Disable("could not gather the instance owner values", gathered.Error());
            return;
        }
    }

    // 포트 앞 tick(9.10.6절 — 타일 다시 정하기 뒤 한 번, 매개변수 채우기 앞. 실패한 인스턴스는 이
    // 프레임 시뮬레이션 전에 끝난다).
    if (!TickPorts(args.deltaTime, false)) {
        return;
    }

    // 앞 tick이 모든 인스턴스를 끝냈으면 맨 앞의 빈 묶음처럼 이 프레임을 건너뛴다(시스템 단계
    // uniform은 첫 인스턴스 값으로 채우므로 빈 목록으로 진행할 수 없다. tick 수도 늘리지 않는다).
    if (running_.IsEmpty() && pending_.IsEmpty()) {
        return;
    }

    const int32 existing = static_cast<int32>(running_.Size());
    const int32 spawnCount = static_cast<int32>(pending_.Size());
    for (PlumeSystemInstance* instance : pending_) {
        if (auto gathered = GatherFrame(*instance, args, runningBefore, stamp); !gathered) {
            Disable("could not gather the instance owner values", gathered.Error());
            return;
        }

        SetInstanceState(*instance, PlumeSystemInstanceState::Running);
        instance->row_ = static_cast<int32>(running_.Size());
        (void)running_.TryPushBack(instance); // 위에서 자리를 잡았다
    }

    pending_.Clear();
    if (auto filled = FillParameters(); !filled) {
        Disable("could not fill the instance parameters", filled.Error());
        return;
    }

    if (spawnCount > 0) {
        if (auto spawned = RunSpawn(existing, spawnCount); !spawned) {
            Disable("the system spawn script failed", spawned.Error());
            return;
        }
    }

    if (auto updated = RunUpdate(existing, spawnCount); !updated) {
        Disable("the system update script failed", updated.Error());
        return;
    }

    TransferResults();
    if (disabled_) {
        return;
    }

    CollectPortSpawns();

    if (args.deltaTime >= EmitterTickMinDeltaTime) {
        TickEmitters(args);
    }

    // 이번 프레임 값을 이전 프레임 값으로 둔다(UE FlipParameterBuffers — 이미터 tick 뒤, dt가
    // 작아 이미터가 돌지 않은 프레임도. 일시정지 인스턴스는 running_에 없다).
    for (PlumeSystemInstance* instance : running_) {
        instance->CopyPreviousFrame();
    }

    if (auto completed = CompleteInstances(); !completed) {
        Disable("could not remove completed instances", completed.Error());
        return;
    }

    // 포트 뒤 tick(UE FinalizeTick — 완료 처리 뒤 아직 실행 중인 인스턴스만, 9.10.6절).
    if (!TickPorts(args.deltaTime, true)) {
        return;
    }

    ++tickCount_;
}

Result<void> PlumeSystemBatch::GatherFrame(PlumeSystemInstance& instance,
                                           const PlumeBatchTickArgs& args, int32 runningBefore,
                                           uint32 stamp) noexcept {
    instance.gatherStamp_ = stamp;
    // 소유자 변환·속도·tile(8.19.2절 — 나이를 늘리기 전, UE TickInstanceParameters_GameThread).
    if (auto owner = GatherOwner(instance, args.deltaTime); !owner) {
        return owner;
    }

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
    // 시간 단계 값(UE TickInfo — 08.20-Pu5fTimeAndDeterminism.ko.md 8.20.2절).
    frame.systemCurrentTimeStep = step_.number;
    frame.systemNumTimeSteps = step_.count;
    frame.systemTimeStepFraction = step_.fraction;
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
    ++instance.tickSerial_;
    return Result<void>::Success();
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
    // 포트 결합: 인스턴스별 함수 서술에 이 실행의 행 표를 둔다(첫 행 = inputOffset — 9.10.5절).
    const bool spawn = run == PlumeSystemRunSpawn;
    SetPortCallRows(spawn, inputOffset);
    PlumeVmExecuteArgs args;
    args.externals = spawn ? spawnExternals_.View() : updateExternals_.View();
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
    // UE Tick_Concurrent: 끝난 인스턴스는 건너뛰고, tick할 이미터(ShouldTick)의 PreTick을 실행
    // 순서로 모두 돈 뒤 Tick을 실행 순서로 돈다(PreTick은 ShouldTick을 바꾸지 않는다).
    const ParticleBuffer* instances = instanceData_.CurrentData();
    for (usize row = 0; row < running_.Size(); ++row) {
        PlumeSystemInstance& instance = *running_[row];
        if (instance.actual_ == PlumeExecutionState::Complete ||
            instance.actual_ == PlumeExecutionState::Disabled) {
            continue;
        }

        // 이미터는 컴파일 실행 순서(emitterOrder — 켜진 이미터만, 08.21.5절)로 돈다. 꺼진 이미터는
        // tick하지 않는다(입자 데이터셋이 없다).
        const Span<const int32> order = compiled_->emitterOrder.View();
        for (const int32 slot : order) {
            PlumeEmitterInstance& emitter = *instance.emitters_[static_cast<usize>(slot)];
            if (emitter.ShouldTick()) {
                emitter.PreTick();
            }
        }

        PlumeScriptInputSources sources = InstanceSources(
            instance, instance.frame_, instance.userIndices_.View(), instance.userWarnings_.View());
        sources.instances = instances;
        sources.instanceRow = static_cast<int32>(row);
        // UE Tick_Concurrent: tick할 이미터가 없으면 경계도 그대로다.
        bool hasTickingEmitters = false;
        PlumeEmitterBoundsInputs bounds;
        bounds.systemFixed = &systemFixedBounds_;
        bounds.relativeTransform = &instance.relativeTransform_;
        bounds.systemName = name_.View();
        const Span<const UniquePtr<PlumeEmitterInstance>> emitters = instance.emitters_.View();
        for (const int32 slot : order) {
            const usize index = static_cast<usize>(slot);
            PlumeEmitterInstance& emitter = *instance.emitters_[index];
            if (!emitter.ShouldTick()) {
                // 쉬는 이미터는 자기 생성기 이벤트를 비운다(받는 쪽이 지난 이벤트를 다시 받지
                // 않는다 — PUD157).
                emitter.ClearEvents();
                continue;
            }

            hasTickingEmitters = true;
            bounds.emitterFixed = &instance.emitterRuntimeFixedBounds_[index];
            // 포트 생성 실행 알림은 이 tick 동안만 둔다(12.15.7절).
            PortSpawnSink sink(*this, instance, slot);
            emitter.portSpawnSink_ = emitter.portSpawns_.IsEmpty() ? nullptr : &sink;
            emitter.Tick(args.deltaTime, emitters, sources, instance.emitterFrames_[index],
                         args.vmOptions, args.scheduler, bounds);
            emitter.portSpawnSink_ = nullptr;
        }

        if (hasTickingEmitters) {
            UpdateSystemBounds(instance, args);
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

        if (auto removed = RemoveRunningRow(index); !removed) {
            return removed;
        }

        FinishInstance(instance, false);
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

void PlumeSystemBatch::Disable(StringView reason, ErrorCode error) noexcept {
    if (disabled_) {
        return;
    }

    disabled_ = true;
    Log::Warning(LogPlume, "System batch disabled: {Reason} ({Error})", reason,
                 StringView(ErrorCodeName(error)));
    // 완료 처리와 같은 마무리다: 실제 Disabled, 요청 Complete, 이미터 강제 완료, 행 비움.
    // 알림은 external 거짓이다(UE는 Disabled 인스턴스를 다음 FinalizeTick의 HandleCompletion으로
    // 끝낸다). 대기열은 Tick·공개 API가 돌아가기 전에 비운다.
    for (PlumeSystemInstance* instance : running_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance, false);
    }

    for (PlumeSystemInstance* instance : pending_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance, false);
    }

    // 일시정지 인스턴스도 같다(UE는 Paused 인스턴스도 시뮬레이션과 함께 끝낸다).
    for (PlumeSystemInstance* instance : paused_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance, false);
    }

    for (PlumeSystemInstance* instance : pendingPaused_) {
        instance->actual_ = PlumeExecutionState::Disabled;
        FinishInstance(*instance, false);
    }

    running_.Clear();
    pending_.Clear();
    paused_.Clear();
    pendingPaused_.Clear();
    if (auto reset = pausedData_.ResetBuffers(); !reset) {
        Log::Warning(LogPlume,
                     "System batch could not prepare empty paused rows ({Error}); it keeps no "
                     "paused buffer",
                     StringView(ErrorCodeName(reset.Error())));
    }
    // 읽는 쪽이 버퍼를 다 쥐었으면 빈 버퍼를 잡지 못한다: 현재 버퍼 없이 둔다(Disabled 묶음은 행을
    // 다시 쓰지 않는다 — 8.17.8절).
    if (auto reset = instanceData_.ResetBuffers(); !reset) {
        Log::Warning(LogPlume,
                     "System batch could not prepare empty instance rows ({Error}); it keeps no "
                     "instance buffer",
                     StringView(ErrorCodeName(reset.Error())));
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

usize PlumeSystemBatch::PausedCount() const noexcept {
    return paused_.Size() + pendingPaused_.Size();
}

const ParticleSet& PlumeSystemBatch::PausedData() const noexcept {
    return pausedData_;
}

const ParticleSet& PlumeSystemBatch::InstanceData() const noexcept {
    return instanceData_;
}

const PlumeCompiledSystemData& PlumeSystemBatch::Compiled() const noexcept {
    return *compiled_;
}

} // namespace rocks
