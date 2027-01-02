#include "PlumeAllocator.h"
#include "PlumeEmitterBoundsInputs.h"
#include "PlumeLog.h"

#include <Platform/Fatal.h>
#include <Plume/ParticleAllocation.h>
#include <Plume/ParticleAllocationEstimate.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSimSeeds.h>

namespace rocks {
namespace {

constexpr uint32 ParticleDataSet = 0;

// 생성 합계 상한이다(int32 넘침 없이 전역 상한을 넘었음을 알릴 만큼만 센다).
constexpr int64 SpawnTotalCap = static_cast<int64>(PlumeMaxCpuParticlesPerEmitter) + 1;

int32 Smaller(int32 left, int32 right) noexcept {
    return left < right ? left : right;
}

// 이미터 고정 경계가 비었을 때의 값이다(UE GetDefaultFixedBounds ±100).
PlumeBounds DefaultEmitterFixedBounds() noexcept {
    const Vec3d extent(PlumeDefaultEmitterFixedExtent, PlumeDefaultEmitterFixedExtent,
                       PlumeDefaultEmitterFixedExtent);
    return PlumeBounds::FromMinMax(-extent, extent);
}

// 이벤트 생성의 InterpStartDt 배율이다(UE — dt × 0.5, 08.21.5절 5단계).
constexpr float EventSpawnStartDtScale = 0.5f;

int64 Capped(int64 value) noexcept {
    return value < SpawnTotalCap ? value : SpawnTotalCap;
}

} // namespace

PlumeEmitterInstance::PlumeEmitterInstance() noexcept
    : spawnRequests_(detail::PlumeAllocator()), spawnUniforms_(detail::PlumeAllocator()),
      updateUniforms_(detail::PlumeAllocator()), previousSpawnUniforms_(detail::PlumeAllocator()),
      eventSets_(detail::PlumeAllocator()), eventCounts_(detail::PlumeAllocator()),
      handlerUniforms_(detail::PlumeAllocator()), handlerUniformStarts_(detail::PlumeAllocator()),
      grabbed_(detail::PlumeAllocator()), eventSpawns_(detail::PlumeAllocator()),
      portSpawns_(detail::PlumeAllocator()), bindings_(detail::PlumeAllocator()),
      portBindings_(detail::PlumeAllocator()) {
}

PlumeEmitterInstance::~PlumeEmitterInstance() noexcept {
    // 인스턴스가 없어지면 할당 추정 기록을 지운다(8.16.6절 인스턴스 제거).
    if (scripts_ != nullptr && scripts_->Settings().estimate != nullptr) {
        scripts_->Settings().estimate->Forget(ReporterKey());
    }
}

PlumeExecutionState PlumeEmitterInstance::ExecutionState() const noexcept {
    return state_;
}

void PlumeEmitterInstance::SetExecutionState(PlumeExecutionState state) noexcept {
    if (state_ != PlumeExecutionState::Disabled) {
        state_ = state;
    }
}

bool PlumeEmitterInstance::IsComplete() const noexcept {
    return state_ == PlumeExecutionState::Complete || state_ == PlumeExecutionState::Disabled;
}

void PlumeEmitterInstance::InitializeState(PlumeExecutionState state) noexcept {
    state_ = state;
}

Result<void>
PlumeEmitterInstance::InitializeParticles(const PlumeEmitterScripts& scripts) noexcept {
    if (auto initialized = particles_.Init(scripts.Compiled().particleLayout); !initialized) {
        return initialized;
    }

    const PlumeScriptInputPlan& spawn = scripts.SpawnPlan();
    const PlumeScriptInputPlan& update = scripts.UpdatePlan();
    if (auto resized = spawnUniforms_.TryResize(spawn.UniformCount()); !resized) {
        return resized;
    }

    if (auto resized = updateUniforms_.TryResize(update.UniformCount()); !resized) {
        return resized;
    }

    for (uint32& slot : spawnUniforms_) {
        slot = 0;
    }

    for (uint32& slot : updateUniforms_) {
        slot = 0;
    }

    // 보간 생성의 User·InstanceAttribute 이전 값 사본이다(UE CopyCurrToPrev — 08.18.4절).
    if (spawn.HasPreviousCopies()) {
        if (auto resized = previousSpawnUniforms_.TryResize(spawn.UniformCount()); !resized) {
            return resized;
        }

        for (uint32& slot : previousSpawnUniforms_) {
            slot = 0;
        }
    }

    spawn.FillConstants(spawnUniforms_.View());
    update.FillConstants(updateUniforms_.View());
    if (auto events = InitializeEvents(scripts); !events) {
        return events;
    }

    scripts_ = &scripts;
    // UE MaxAllocationCount = GetMaxParticleCountEstimate()(초기화 때 — :248).
    const ParticleAllocationEstimate* estimate = scripts.Settings().estimate;
    maxAllocation_ = estimate != nullptr ? estimate->Estimate() : 0;
    return Result<void>::Success();
}

void PlumeEmitterInstance::RebindScripts(const PlumeEmitterScripts& scripts) noexcept {
    ParticleAllocationEstimate* const previous =
        scripts_ != nullptr ? scripts_->Settings().estimate : nullptr;
    const PlumeEmitterSimSettings& settings = scripts.Settings();
    scripts_ = &scripts;
    if (previous == settings.estimate) {
        return;
    }

    if (previous != nullptr) {
        previous->Forget(ReporterKey());
    }

    // 새 추정은 최대치가 커질 때만 알림을 받으므로 지금까지의 최대치를 바로
    // 알린다(AutomaticEstimate만 — Tick의 알림 규칙과 같다).
    if (settings.allocation == ParticleAllocationMode::AutomaticEstimate &&
        settings.estimate != nullptr && maxAllocation_ > 0) {
        (void)settings.estimate->Report(ReporterKey(), maxAllocation_);
    }
}

Span<const PlumeSpawnRequest> PlumeEmitterInstance::SpawnRequests() const noexcept {
    return spawnRequests_.View();
}

Span<PlumeSpawnRequest> PlumeEmitterInstance::MutableSpawnRequests() noexcept {
    return spawnRequests_.View();
}

Result<void> PlumeEmitterInstance::ResetSpawnRequests(usize count) noexcept {
    if (auto resized = spawnRequests_.TryResize(count); !resized) {
        return resized;
    }

    for (PlumeSpawnRequest& request : spawnRequests_) {
        request = PlumeSpawnRequest{};
    }

    return Result<void>::Success();
}

const PlumeEngineEmitterFrame& PlumeEmitterInstance::Frame() const noexcept {
    return frame_;
}

PlumeEngineEmitterFrame& PlumeEmitterInstance::MutableFrame() noexcept {
    return frame_;
}

const ParticleSet& PlumeEmitterInstance::Particles() const noexcept {
    return particles_;
}

int32 PlumeEmitterInstance::NumParticles() const noexcept {
    const ParticleBuffer* current = particles_.CurrentData();
    return current != nullptr ? current->InstanceCount() : 0;
}

uint32 PlumeEmitterInstance::TickCount() const noexcept {
    return tickCount_;
}

void PlumeEmitterInstance::HandleCompletion() noexcept {
    if (state_ == PlumeExecutionState::Disabled) {
        return;
    }

    state_ = PlumeExecutionState::Complete;
    for (PlumeSpawnRequest& request : spawnRequests_) {
        request = PlumeSpawnRequest{};
    }

    ResetParticles();
}

void PlumeEmitterInstance::ResetSimulation(bool killExisting, int32 instanceSeed) noexcept {
    bounds_ = PlumeBounds();
    boundsDynamic_ = false;
    frame_.age = 0.0f;
    tickCount_ = 0;
    frame_.instanceSeed = instanceSeed;
    if (state_ == PlumeExecutionState::Disabled) {
        return;
    }

    state_ = PlumeExecutionState::Active;
    if (killExisting) {
        ResetParticles();
        frame_.totalSpawnedParticles = 0;
    }
}

void PlumeEmitterInstance::DisableAndClear() noexcept {
    for (PlumeSpawnRequest& request : spawnRequests_) {
        request = PlumeSpawnRequest{};
    }

    ResetParticles();
    state_ = PlumeExecutionState::Disabled;
}

bool PlumeEmitterInstance::ShouldTick() const noexcept {
    if (scripts_ == nullptr) {
        return false;
    }

    return state_ == PlumeExecutionState::Active || NumParticles() > 0;
}

void PlumeEmitterInstance::PreTick() noexcept {
    if (IsComplete()) {
        return;
    }

    ++tickCount_;
    particles_.SetAcquireTag(static_cast<int32>(tickCount_));
}

void PlumeEmitterInstance::Tick(float deltaTime,
                                Span<const UniquePtr<PlumeEmitterInstance>> emitters,
                                const PlumeScriptInputSources& sources,
                                PlumeEngineEmitterFrame& slot, const PlumeVmExecuteOptions& options,
                                WorkerScheduler* scheduler,
                                const PlumeEmitterBoundsInputs& bounds) noexcept {
    // UE HandleCompletion(false): Complete면 버퍼를 비우고, Disabled면 그대로 둔다.
    if (IsComplete()) {
        if (state_ == PlumeExecutionState::Complete) {
            ResetParticles();
        }

        return;
    }

    frame_.age += deltaTime;
    if (state_ == PlumeExecutionState::InactiveClear) {
        ResetParticles();
        state_ = PlumeExecutionState::Inactive;
        return;
    }

    const int32 previous = NumParticles();
    if (previous == 0 && state_ != PlumeExecutionState::Active) {
        ResetParticles();
        return;
    }

    // 이벤트 2단계(08.21.5절): 원천 버퍼를 잡고 SpawnedParticles 생성 목록을 만든다. 잡은 버퍼는
    // 아래 모든 return 길에서 놓는다.
    int64 eventSpawnTotal = GrabEventSources(emitters);
    // 생성 합계: Active일 때만 양수 count를 더한다(UE SpawnTotal).
    int64 spawnTotal = 0;
    if (state_ == PlumeExecutionState::Active) {
        for (const PlumeSpawnRequest& request : spawnRequests_) {
            if (request.count > 0) {
                spawnTotal = Capped(spawnTotal + request.count);
            }
        }

        // 포트 생성 항목도 생성 합계에 든다(12.15.7절 — UE DI spawn info).
        for (const PlumePortSpawnEntry& entry : portSpawns_) {
            if (entry.count > 0) {
                spawnTotal = Capped(spawnTotal + entry.count);
            }
        }
    } else {
        portSpawns_.Clear();
    }

    const PlumeEmitterSimSettings& settings = scripts_->Settings();
    ParticleAllocationEstimate* estimate = settings.estimate;
    const int32 required = static_cast<int32>(
        Capped(Capped(static_cast<int64>(previous) + spawnTotal) + eventSpawnTotal));
    const ParticleAllocation plan =
        ComputeParticleAllocation(settings.allocation, settings.preAllocationCount,
                                  estimate != nullptr ? estimate->Estimate() : 0, required);
    int32 allocation = plan.allocation;
    if (allocation > maxAllocation_) {
        maxAllocation_ = allocation;
        if (settings.allocation == ParticleAllocationMode::AutomaticEstimate &&
            estimate != nullptr) {
            (void)estimate->Report(ReporterKey(), allocation);
        }
    }

    if (plan.overLimit) {
        // UE: 추정을 모두 지우고(그대로 두면 이 상태에 갇힌다) 이번 프레임 생성을 모두 버린다.
        if (!limitWarned_) {
            limitWarned_ = true;
            Log::Warning(LogPlume,
                         "Emitter {Name} tried to exceed the CPU particle limit (limit {Limit}, "
                         "requested {Requested}); new particles are skipped",
                         scripts_->Compiled().name.View(), PlumeMaxCpuParticlesPerEmitter,
                         required);
        }

        if (estimate != nullptr) {
            estimate->Clear();
        }

        allocation = previous;
        spawnTotal = 0;
        eventSpawnTotal = 0;
        eventSpawns_.Clear();
        portSpawns_.Clear();
    }

    if (allocation < previous) {
        platform::Fatal("Plume emitter allocation is smaller than its live particle count");
    }

    // 입자 스크립트 엔진 값: 묶음이 모은 이 이미터 원소 위에 tick 값을 덮어쓴다(UE
    // EditEmitterParameters — 나이·생성 누계).
    slot.age = frame_.age;
    slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
    slot.executionCount = previous;
    slot.spawnGroup = 0;
    slot.spawnInterval = 0.0f;
    slot.interpStartDt = 0.0f;
    const PlumeScriptInputPlan& spawnPlan = scripts_->SpawnPlan();
    scripts_->UpdatePlan().FillUniforms(updateUniforms_.View(), sources);
    spawnPlan.FillUniforms(spawnUniforms_.View(), sources);
    // 보간 생성 이전 값(08.18.4절): 재설정 뒤 첫 Tick은 실행 전에 지금 값을 이전 값으로 복사한다
    // (UE TickCount == 0 — Plume은 PreTick이 늘린 뒤라 1).
    const bool previousCopies = spawnPlan.HasPreviousCopies();
    if (previousCopies) {
        if (tickCount_ == 1) {
            CopySpawnUniformsToPrevious();
        }

        spawnPlan.FillPreviousCopies(spawnUniforms_.View(), previousSpawnUniforms_.View());
    }

    // 처리기 uniform도 생성·갱신과 함께 채운다(08.21.5절 처리기 uniform).
    for (usize handler = 0; handler < scripts_->HandlerCount(); ++handler) {
        const usize start = handlerUniformStarts_[handler];
        scripts_->HandlerPlan(handler).FillUniforms(
            Span<uint32>(handlerUniforms_.Data() + start,
                         handlerUniformStarts_[handler + 1] - start),
            sources);
    }

    // 이번 tick 생성 행(일반 + 이벤트 — 둘 다 생성 스크립트로 만든다)이다. 실제로 만드는 수는
    // 할당 남은 자리까지라(아래 remaining) 생성 쪽 이벤트 행·ID 표도 그 수로 자른다 — FixedCount는
    // need가 커도 한도 초과가 아니어서 자르지 않으면 할당 상한을 넘는다.
    const int64 wantedRows = Capped(spawnTotal + eventSpawnTotal);
    const int64 freeRows = static_cast<int64>(allocation - previous);
    const int32 spawnRows = static_cast<int32>(wantedRows < freeRows ? wantedRows : freeRows);
    if (auto begun = particles_.BeginSimulate(); !begun) {
        ReleaseEventSources();
        FailTick("could not begin the particle simulation", begun.Error());
        return;
    }

    if (auto allocated = particles_.Allocate(allocation); !allocated) {
        particles_.EndSimulate(false);
        ReleaseEventSources();
        FailTick("could not allocate particles", allocated.Error());
        return;
    }

    const bool persistentIds = scripts_->Compiled().particleLayout.RequiresPersistentIds();
    if (persistentIds) {
        if (auto opened = particles_.BeginIdUpdate(spawnRows); !opened) {
            particles_.EndSimulate(false);
            ReleaseEventSources();
            FailTick("could not prepare the particle ID table", opened.Error());
            return;
        }
    }

    const auto abandon = [&](StringView reason, ErrorCode error) noexcept {
        if (persistentIds) {
            particles_.EndIdUpdate();
        }

        particles_.EndSimulate(false);
        EndEvents(false);
        ReleaseEventSources();
        FailTick(reason, error);
    };

    // 이벤트 4단계: 생성기 쓰기 버퍼(갱신에서 씀 = 앞 입자, 생성에서 씀 = 생성 행).
    if (auto opened = BeginEvents(previous, spawnRows); !opened) {
        abandon("could not allocate event buffers", opened.Error());
        return;
    }

    PlumeVmExecutionReport report;
    int32 kept = 0;
    if (previous > 0) {
        BindWriterEvents(scripts_->UpdateProgram(), false,
                         particles_.MakeVmBinding(0, 0, ParticleBindingInput::Current));
        auto updated = Execute(PlumeEmitterUpdateScript, updateUniforms_.View(), bindings_.View(),
                               previous, PlumeParticleRunUpdate, options, scheduler, &report);
        auto counted = updated ? CountWriterEvents(false, report, previous)
                               : Result<void>::Failure(updated.Error());
        if (!counted) {
            abandon("the particle update script failed", counted.Error());
            return;
        }

        kept = updated.Value();
    }

    // 새 입자 생성(생성 합계 > 0일 때만 — UE :1667, 그래서 Inactive는 생성 정보가 남아도 만들지
    // 않는다). NoInterpolation이면 새 입자는 이 프레임 갱신을 건너뛰고, 보간 생성이면 생성
    // 프로그램이 갱신 부분까지 돈다(08.18.4절 — 같은 binding).
    int32 remaining = allocation - previous;
    int32 spawned = 0;
    if (spawnTotal > 0) {
        for (usize index = 0; index < spawnRequests_.Size(); ++index) {
            const PlumeSpawnRequest& request = spawnRequests_[index];
            // 음수 count는 건너뛰고 남은 자리를 바꾸지 않는다(8.16.8절 — UE와 달리 할당을 넘지
            // 않게).
            const int32 count = request.count > 0 ? Smaller(request.count, remaining) : 0;
            if (count <= 0) {
                continue;
            }

            slot.executionCount = count;
            slot.spawnGroup = request.spawnGroup;
            slot.spawnInterval = request.intervalDt;
            slot.interpStartDt = request.interpStartDt;
            slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
            scripts_->SpawnPlan().RefillRunUniforms(spawnUniforms_.View(), *sources.frame);
            const int32 offset = kept + spawned;
            BindWriterEvents(scripts_->SpawnProgram(), true,
                             particles_.MakeVmBinding(offset, offset, scripts_->SpawnInput()));
            auto made = Execute(PlumeEmitterSpawnScript, spawnUniforms_.View(), bindings_.View(),
                                count, PlumeParticleSpawnRun(static_cast<uint32>(index)), options,
                                scheduler, &report);
            auto counted =
                made ? CountWriterEvents(true, report, count) : Result<void>::Failure(made.Error());
            if (!counted) {
                abandon("the particle spawn script failed", counted.Error());
                return;
            }

            spawned += made.Value();
            // UE TotalSpawnedParticles += Num(생성 스크립트가 버린 행도 센다).
            frame_.totalSpawnedParticles += count;
            remaining -= count;
        }
    }

    // 포트 생성(12.15.7절): 스크립트 생성 뒤, 이벤트 생성 앞에 목록 차례로 min(수, 남은 자리)개를
    // 생성 스크립트로 만든다(SpawnInterval 0, InterpStartDt 0, SpawnGroup은 항목 값). 실행 앞뒤로
    // 낸 포트에 알리고(GetNDCSpawnData), 실제 만든 수와 첫 행을 항목에 적는다.
    for (usize index = 0; index < portSpawns_.Size(); ++index) {
        PlumePortSpawnEntry& entry = portSpawns_[index];
        const int32 count = entry.count > 0 ? Smaller(entry.count, remaining) : 0;
        entry.count = 0;
        if (count <= 0) {
            continue;
        }

        slot.executionCount = count;
        slot.spawnGroup = entry.spawnGroup;
        slot.spawnInterval = 0.0f;
        slot.interpStartDt = 0.0f;
        slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
        scripts_->SpawnPlan().RefillRunUniforms(spawnUniforms_.View(), *sources.frame);
        const int32 offset = kept + spawned;
        BindWriterEvents(scripts_->SpawnProgram(), true,
                         particles_.MakeVmBinding(offset, offset, scripts_->SpawnInput()));
        PlumePortSpawnEntry running = entry;
        running.count = count;
        running.start = offset;
        if (portSpawnSink_ != nullptr) {
            portSpawnSink_->BeginPortSpawnRun(&running);
        }

        auto made = Execute(PlumeEmitterSpawnScript, spawnUniforms_.View(), bindings_.View(), count,
                            PlumeParticlePortSpawnRun(static_cast<uint32>(index)), options,
                            scheduler, &report);
        if (portSpawnSink_ != nullptr) {
            portSpawnSink_->BeginPortSpawnRun(nullptr);
        }

        auto counted =
            made ? CountWriterEvents(true, report, count) : Result<void>::Failure(made.Error());
        if (!counted) {
            abandon("the particle spawn script failed for a port spawn", counted.Error());
            return;
        }

        entry.start = offset;
        entry.count = made.Value();
        spawned += made.Value();
        frame_.totalSpawnedParticles += count;
        remaining -= count;
    }

    // 이벤트 5단계: 일반 생성 뒤 처리기·목록 차례로 min(수, 남은 자리)개를 생성 스크립트로 만든다
    // (SpawnInterval 0, InterpStartDt dt × 0.5, SpawnGroup 0). 실제 만든 수로 목록을 고친다.
    const int32 eventSpawnStart = kept + spawned;
    for (PlumeEventSpawnEntry& entry : eventSpawns_) {
        const int32 count = Smaller(entry.count, remaining);
        entry.count = 0;
        if (count <= 0) {
            continue;
        }

        slot.executionCount = count;
        slot.spawnGroup = 0;
        slot.spawnInterval = 0.0f;
        slot.interpStartDt = deltaTime * EventSpawnStartDtScale;
        slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
        scripts_->SpawnPlan().RefillRunUniforms(spawnUniforms_.View(), *sources.frame);
        const int32 offset = kept + spawned;
        BindWriterEvents(scripts_->SpawnProgram(), true,
                         particles_.MakeVmBinding(offset, offset, scripts_->SpawnInput()));
        auto made = Execute(PlumeEmitterSpawnScript, spawnUniforms_.View(), bindings_.View(), count,
                            PlumeParticleEventSpawnRun(static_cast<uint32>(entry.handler),
                                                       static_cast<uint32>(entry.row)),
                            options, scheduler, &report);
        auto counted =
            made ? CountWriterEvents(true, report, count) : Result<void>::Failure(made.Error());
        if (!counted) {
            abandon("the particle spawn script failed for an event", counted.Error());
            return;
        }

        entry.start = offset;
        entry.count = made.Value();
        spawned += made.Value();
        frame_.totalSpawnedParticles += count;
        remaining -= count;
    }

    if (persistentIds) {
        particles_.EndIdUpdate();
    }

    particles_.SetDestinationCount(kept + spawned);
    // 이번 프레임 생성 수다(UE NumAfterSpawn − NumBeforeSpawn — 일반·이벤트 생성에서 생성
    // 스크립트가 남긴 행, 09.16.3절).
    particles_.SetDestinationSpawnedCount(spawned);
    particles_.EndSimulate();
    EndEvents(true);
    // 이벤트 6·7단계: 처리기(입자 버퍼를 닫은 뒤 — 새 쓰기 버퍼에 돈다).
    auto handled = RunSpawnedHandlers(eventSpawnStart, sources, slot, options, scheduler);
    if (handled) {
        handled = RunEveryParticleHandlers(sources, slot, options, scheduler);
    }

    // 이벤트 8단계: 잡은 원천 버퍼를 놓는다.
    ReleaseEventSources();
    if (!handled) {
        FailTick("an event handler script failed", handled.Error());
        return;
    }

    frame_.numParticles = NumParticles();
    slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
    // UE PostTick CopyCurrToPrev: 이번 실행의 지금 값이 다음 Tick의 이전 값이다.
    if (previousCopies) {
        CopySpawnUniformsToPrevious();
    }

    UpdateBounds(bounds, *sources.frame);
}

void PlumeEmitterInstance::UpdateBounds(const PlumeEmitterBoundsInputs& inputs,
                                        const PlumeEngineFrame& frame) noexcept {
    boundsDynamic_ = false;
    bounds_ = PlumeBounds();
    const PlumeEmitterSimSettings& settings = scripts_->Settings();
    if (inputs.emitterFixed->valid) {
        bounds_ = *inputs.emitterFixed;
        return;
    }

    if (inputs.systemFixed->valid) {
        bounds_ = *inputs.systemFixed;
        return;
    }

    switch (settings.boundsMode) {
    case PlumeBoundsMode::Fixed:
        bounds_ = settings.fixedBounds.valid ? settings.fixedBounds : DefaultEmitterFixedBounds();
        return;
    case PlumeBoundsMode::Dynamic: {
        // GPU 이미터는 기본 고정 경계다(UE — GPU 동적 경계 없음. GPU는 PU9까지 Disabled).
        if (settings.simTarget != PlumeSimTarget::Cpu) {
            bounds_ = DefaultEmitterFixedBounds();
            return;
        }

        const ParticleBuffer* current = particles_.CurrentData();
        if (current == nullptr) {
            return;
        }

        const PlumeBounds dynamic = scripts_->BoundsCalculators().Calculate(
            *current, NumParticles(), *inputs.relativeTransform, settings.localSpace);
        if (!dynamic.valid) {
            return;
        }

        boundsDynamic_ = true;
        bounds_ =
            settings.localSpace ? dynamic : dynamic.TransformedBy(Mat4d(frame.ownerWorldToLocal));
        return;
    }
    case PlumeBoundsMode::Programmable:
        // 8.12절 결정(UE와 다름): 경계를 쓰는 것이 없으면 한 번 알린다(데이터 포트는 PU7).
        if (!programmableWarned_) {
            programmableWarned_ = true;
            Log::Warning(LogPlume,
                         "Emitter {Name} in system {System} uses programmable bounds but nothing "
                         "sets them; set fixed bounds on the system",
                         scripts_->Compiled().name.View(), inputs.systemName);
        }

        return;
    }
}

const PlumeBounds& PlumeEmitterInstance::Bounds() const noexcept {
    return bounds_;
}

bool PlumeEmitterInstance::BoundsDynamic() const noexcept {
    return boundsDynamic_;
}

void PlumeEmitterInstance::CopySpawnUniformsToPrevious() noexcept {
    // 두 배열은 같은 크기다(InitializeParticles — 생성 계획 UniformCount).
    for (usize index = 0; index < previousSpawnUniforms_.Size(); ++index) {
        previousSpawnUniforms_[index] = spawnUniforms_[index];
    }
}

Result<int32> PlumeEmitterInstance::Execute(usize script, Span<const uint32> uniforms,
                                            Span<const PlumeVmDataSetBinding> bindings,
                                            int32 rowCount, uint32 run,
                                            const PlumeVmExecuteOptions& options,
                                            WorkerScheduler* scheduler,
                                            PlumeVmExecutionReport* report) noexcept {
    const PlumeVmProgram& program = scripts_->Program(script);
    // 포트 결합은 외부 함수 선언 수와 같다(묶음이 포트 데이터를 초기화하며 채운다 — 9.10.5절).
    // 결합 전(포트 데이터 없음)에 외부 함수가 있는 프로그램을 돌리면 묶음 계약 위반이다.
    const Span<const PlumeVmBoundExternal> externals = script < portBindings_.Size()
                                                           ? portBindings_[script].View()
                                                           : Span<const PlumeVmBoundExternal>();
    if (externals.Size() != program.ExternalCount()) {
        return Result<int32>::Failure(ErrorCode::NotReady);
    }

    PlumeVmExecuteArgs args;
    args.externals = externals;
    args.rowCount = rowCount;
    args.uniforms = uniforms;
    args.dataSets = bindings;
    args.randomSeed = PlumeParticleRunSeed(frame_.instanceSeed, frame_.randomSeed, tickCount_, run);
    args.options = options;
    args.scheduler = scheduler;
    auto executed = ExecutePlumeVm(program, args);
    if (!executed) {
        return Result<int32>::Failure(executed.Error());
    }

    if (report != nullptr) {
        *report = executed.Value();
    }

    // 남긴 행 수: acquire_index를 쓰면 보고 값(실행 행 수보다 크면 계약 위반), 아니면 실행 행 수다.
    if (!program.UsesAcquireIndex(ParticleDataSet)) {
        return Result<int32>::Success(rowCount);
    }

    const int32 kept = executed.Value().outputCount[ParticleDataSet];
    if (kept < 0 || kept > rowCount) {
        return Result<int32>::Failure(ErrorCode::CorruptData);
    }

    return Result<int32>::Success(kept);
}

void PlumeEmitterInstance::FailTick(StringView reason, ErrorCode error) noexcept {
    // UE PreTick 실행 문맥 실패: ResetSimulation 뒤 Disabled. 묶음·다른 이미터는 계속 돈다.
    Log::Warning(LogPlume, "Emitter {Name} was disabled: {Reason} ({Error})",
                 scripts_->Compiled().name.View(), reason, StringView(ErrorCodeName(error)));
    ResetParticles();
    state_ = PlumeExecutionState::Disabled;
}

void PlumeEmitterInstance::ResetParticles() noexcept {
    if (scripts_ == nullptr) {
        return;
    }

    // 빈 버퍼를 잡지 못해도(읽는 쪽이 버퍼를 모두 쥠·메모리) 셋은 현재 버퍼 없는 빈 상태다(입자
    // 0개). 실패 경로(FailTick)에서 프로세스를 멈추지 않도록 경고만 남긴다.
    if (auto reset = particles_.ResetBuffers(); !reset) {
        Log::Warning(LogPlume,
                     "Emitter {Name} could not prepare an empty particle buffer ({Error}); it has "
                     "no particle buffer until its next simulation step",
                     scripts_->Compiled().name.View(), StringView(ErrorCodeName(reset.Error())));
    }

    frame_.numParticles = 0;
    // 입자를 비우는 자리(끝남·재설정·비활성화·실패·tile 재설정)는 이벤트도 비운다(08.21.5절).
    ClearEvents();
}

uint64 PlumeEmitterInstance::ReporterKey() const noexcept {
    return static_cast<uint64>(reinterpret_cast<uptr>(this));
}

} // namespace rocks
