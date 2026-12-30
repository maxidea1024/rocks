#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Plume/PlumeCompiledEmitterData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumeEngineFrame.h>
#include <Plume/PlumeSimSeeds.h>

// 이미터 인스턴스의 이벤트 부분이다(Docs/Design/Plume/08-Simulation/08.21-Pu5gEvents.ko.md 8.21.5절
// — UE FNiagaraEmitterInstanceImpl 이벤트 데이터셋·처리기 문맥·CalculateEventSpawnCount).
namespace rocks {

namespace {

// 입자 데이터셋 번호다(이벤트 데이터셋은 1부터 — unity 묶음에서 PlumeEmitterInstance.cpp와 겹치지
// 않는 이름).
constexpr uint32 EventsParticleDataSet = 0;
// 이벤트 생성 목록 합의 상한이다(UE CalculateEventSpawnCount — 합이 INT32_MAX 미만일 때만 더한다).
constexpr int64 EventSpawnTotalCap = static_cast<int64>(NumericLimits<int32>::Max());

} // namespace

usize PlumeEmitterInstance::EventGeneratorCount() const noexcept {
    return eventSets_.Size();
}

const ParticleSet& PlumeEmitterInstance::Events(usize index) const noexcept {
    return *eventSets_[index];
}

Result<void> PlumeEmitterInstance::InitializeEvents(const PlumeEmitterScripts& scripts) noexcept {
    const PlumeCompiledEmitterData& compiled = scripts.Compiled();
    eventSets_.Clear();
    for (const PlumeCompiledEventGeneratorData& generator : compiled.eventGenerators) {
        auto set = UniquePtr<ParticleSet>::TryMake(detail::PlumeAllocator());
        if (!set) {
            return Result<void>::Failure(set.Error());
        }

        // 생성기 layout은 컴파일 결과(scripts보다 오래 산다)에 있다.
        if (auto initialized = set.Value()->Init(generator.layout); !initialized) {
            return initialized;
        }

        if (auto pushed = eventSets_.TryPushBack(Move(set.Value())); !pushed) {
            return pushed;
        }
    }

    if (auto resized = eventCounts_.TryResize(eventSets_.Size()); !resized) {
        return resized;
    }

    const usize handlers = scripts.HandlerCount();
    if (auto resized = handlerUniformStarts_.TryResize(handlers + 1); !resized) {
        return resized;
    }

    usize total = 0;
    for (usize handler = 0; handler < handlers; ++handler) {
        handlerUniformStarts_[handler] = total;
        total += scripts.HandlerPlan(handler).UniformCount();
    }

    handlerUniformStarts_[handlers] = total;
    if (auto resized = handlerUniforms_.TryResize(total); !resized) {
        return resized;
    }

    for (uint32& slot : handlerUniforms_) {
        slot = 0;
    }

    for (usize handler = 0; handler < handlers; ++handler) {
        const usize start = handlerUniformStarts_[handler];
        scripts.HandlerPlan(handler).FillConstants(Span<uint32>(
            handlerUniforms_.Data() + start, handlerUniformStarts_[handler + 1] - start));
    }

    if (auto resized = grabbed_.TryResize(handlers); !resized) {
        return resized;
    }

    for (ParticleBuffer*& buffer : grabbed_) {
        buffer = nullptr;
    }

    // 실행 바인딩은 VM 데이터셋 상한까지만이다(tick 안에서 늘리지 않게 미리 잡는다).
    return bindings_.TryReserve(PlumeVmMaxDataSets);
}

void PlumeEmitterInstance::ClearEvents() noexcept {
    for (const UniquePtr<ParticleSet>& set : eventSets_) {
        const ParticleBuffer* current = set->CurrentData();
        if (current == nullptr || current->InstanceCount() == 0) {
            continue;
        }

        // 빈 버퍼를 잡지 못하면(읽는 쪽이 버퍼를 모두 쥠·메모리) 현재 버퍼가 없는 빈 상태다(이벤트
        // 0개 — 받는 쪽은 버퍼 없음을 행 0으로 읽는다).
        if (auto reset = set->ResetBuffers(); !reset) {
            Log::Warning(LogPlume,
                         "Emitter {Name} could not prepare an empty event buffer ({Error}); it has "
                         "no event buffer until its next simulation step",
                         scripts_->Compiled().name.View(),
                         StringView(ErrorCodeName(reset.Error())));
        }
    }
}

int64 PlumeEmitterInstance::GrabEventSources(
    Span<const UniquePtr<PlumeEmitterInstance>> emitters) noexcept {
    eventSpawns_.Clear();
    const PlumeCompiledEmitterData& compiled = scripts_->Compiled();
    int64 total = 0;
    // 결정성 이미터는 InstanceSeed를 넣지 않는다(8.21.5절 — 호스트 난수 차례와 무관하게).
    const int32 instanceSeed = frame_.determinism ? 0 : frame_.instanceSeed;
    for (usize handler = 0; handler < compiled.eventHandlers.Size(); ++handler) {
        const PlumeCompiledEventHandlerData& data = compiled.eventHandlers[handler];
        ParticleBuffer* source = nullptr;
        if (data.sourceEmitter >= 0 && static_cast<usize>(data.sourceEmitter) < emitters.Size()) {
            const PlumeEmitterInstance& emitter = *emitters[static_cast<usize>(data.sourceEmitter)];
            // 원천이 자기면 아직 이번 tick 생성기 버퍼를 열기 전이라 지난 tick 버퍼다(지연 1).
            if (static_cast<usize>(data.sourceGenerator) < emitter.eventSets_.Size()) {
                source =
                    emitter.eventSets_[static_cast<usize>(data.sourceGenerator)]->CurrentData();
            }
        }

        if (source != nullptr) {
            source->AddReadRef();
        }

        grabbed_[handler] = source;
        if (data.mode != PlumeScriptExecutionMode::SpawnedParticles || source == nullptr ||
            state_ != PlumeExecutionState::Active) {
            continue;
        }

        // EveryParticle은 세지 않는다(PUD157). maxEventsPerFrame 0은 상한 없음이다.
        int32 rows = source->InstanceCount();
        if (data.maxEventsPerFrame > 0 && data.maxEventsPerFrame < rows) {
            rows = data.maxEventsPerFrame;
        }

        const bool random = data.randomSpawnNumber && data.minSpawnNumber < data.spawnNumber;
        for (int32 row = 0; row < rows; ++row) {
            const int32 count =
                random
                    ? PlumeEventSpawnNumber(instanceSeed, frame_.randomSeed, tickCount_,
                                            static_cast<uint32>(handler), static_cast<uint32>(row),
                                            data.minSpawnNumber, data.spawnNumber)
                    : data.spawnNumber;
            // UE 압축 그대로: 수가 0이면 빼고, 합이 int32 상한을 넘으면 더하지 않는다.
            if (count <= 0 || total + count >= EventSpawnTotalCap) {
                continue;
            }

            // 실패하면 이 행부터 이번 tick 이벤트 생성을 버린다(경고는 이미터 객체마다 한 번 —
            // 다음 tick에 다시 센다).
            if (!eventSpawns_.TryPushBack(
                    PlumeEventSpawnEntry{static_cast<int32>(handler), row, count, 0})) {
                if (!eventSpawnWarned_) {
                    eventSpawnWarned_ = true;
                    Log::Warning(LogPlume,
                                 "Emitter {Name} could not record event spawns (out of memory); "
                                 "the rest of this frame's event spawns are skipped",
                                 compiled.name.View());
                }

                return total;
            }

            total += count;
        }
    }

    return total;
}

void PlumeEmitterInstance::ReleaseEventSources() noexcept {
    for (ParticleBuffer*& buffer : grabbed_) {
        if (buffer != nullptr) {
            buffer->ReleaseReadRef();
            buffer = nullptr;
        }
    }
}

Result<void> PlumeEmitterInstance::BeginEvents(int32 updateRows, int32 spawnRows) noexcept {
    const PlumeCompiledEmitterData& compiled = scripts_->Compiled();
    for (usize index = 0; index < eventSets_.Size(); ++index) {
        const PlumeCompiledEventGeneratorData& generator = compiled.eventGenerators[index];
        const int64 rows = (generator.spawnDataSet >= 0 ? static_cast<int64>(spawnRows) : 0) +
                           (generator.updateDataSet >= 0 ? static_cast<int64>(updateRows) : 0);
        ParticleSet& set = *eventSets_[index];
        auto begun = set.BeginSimulate();
        if (!begun) {
            eventsOpen_ = true;
            EndEvents(false);
            return Result<void>::Failure(begun.Error());
        }

        eventCounts_[index] = 0;
        // 생성 행은 할당 남은 자리로 잘린 값이라 두 수의 합도 입자 할당(전역 상한 안)을 넘지
        // 않는다.
        if (auto allocated = set.Allocate(static_cast<int32>(rows)); !allocated) {
            eventsOpen_ = true;
            EndEvents(false);
            return allocated;
        }
    }

    eventsOpen_ = true;
    return Result<void>::Success();
}

void PlumeEmitterInstance::EndEvents(bool commit) noexcept {
    if (!eventsOpen_) {
        return;
    }

    eventsOpen_ = false;
    for (usize index = 0; index < eventSets_.Size(); ++index) {
        ParticleSet& set = *eventSets_[index];
        if (set.DestinationData() == nullptr) {
            continue;
        }

        if (commit) {
            set.SetDestinationCount(eventCounts_[index]);
        }

        set.EndSimulate(commit);
    }
}

void PlumeEmitterInstance::BindWriterEvents(const PlumeVmProgram& program, bool spawn,
                                            const PlumeVmDataSetBinding& particle) noexcept {
    // 데이터셋 수는 로드가 1 + 이 스크립트를 쓰는 생성기 수로 맞췄다(PlumeEmitterScripts).
    bindings_.Clear();
    for (uint32 dataSet = 0; dataSet < program.DataSetCount(); ++dataSet) {
        (void)bindings_.TryPushBack(dataSet == EventsParticleDataSet ? particle
                                                                     : PlumeVmDataSetBinding{});
    }

    const PlumeCompiledEmitterData& compiled = scripts_->Compiled();
    for (usize index = 0; index < eventSets_.Size(); ++index) {
        const PlumeCompiledEventGeneratorData& generator = compiled.eventGenerators[index];
        const int32 dataSet = spawn ? generator.spawnDataSet : generator.updateDataSet;
        if (dataSet >= 0) {
            bindings_[static_cast<usize>(dataSet)] = eventSets_[index]->MakeVmBinding(
                0, eventCounts_[index], ParticleBindingInput::None);
        }
    }
}

Result<void> PlumeEmitterInstance::CountWriterEvents(bool spawn,
                                                     const PlumeVmExecutionReport& report,
                                                     int32 rowCount) noexcept {
    const PlumeCompiledEmitterData& compiled = scripts_->Compiled();
    for (usize index = 0; index < eventSets_.Size(); ++index) {
        const PlumeCompiledEventGeneratorData& generator = compiled.eventGenerators[index];
        const int32 dataSet = spawn ? generator.spawnDataSet : generator.updateDataSet;
        if (dataSet < 0) {
            continue;
        }

        const int32 written = report.outputCount[dataSet];
        if (written < 0 || written > rowCount) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        eventCounts_[index] += written;
    }

    return Result<void>::Success();
}

void PlumeEmitterInstance::BindHandler(usize handler, const PlumeVmDataSetBinding& particle,
                                       int32 row) noexcept {
    bindings_.Clear();
    (void)bindings_.TryPushBack(particle);
    if (!scripts_->HandlerReadsEvent(handler)) {
        return;
    }

    // 데이터셋 1: 원천 이벤트 행 row를 noadvance로 읽는다(출력 없음 — 08.21.3절). 잡은 버퍼가
    // 없으면 처리기를 돌리지 않는다(호출자가 행 0으로 본다).
    const ParticleBuffer& source = *grabbed_[handler];
    PlumeVmDataSetBinding event;
    event.inputFloat = source.FloatColumns();
    event.inputInt32 = source.Int32Columns();
    event.inputHalf = source.HalfColumns();
    event.inputOffset = row;
    event.inputRowCount = source.InstanceCount();
    (void)bindings_.TryPushBack(event);
}

Span<uint32> PlumeEmitterInstance::RefillHandlerUniforms(usize handler, int32 count,
                                                         const PlumeScriptInputSources& sources,
                                                         PlumeEngineEmitterFrame& slot) noexcept {
    // 처리기 문맥에는 생성 바인딩이 없다(SpawnInterval·InterpStartDt·SpawnGroup 0 — 8.21.3절).
    slot.executionCount = count;
    slot.spawnGroup = 0;
    slot.spawnInterval = 0.0f;
    slot.interpStartDt = 0.0f;
    slot.totalSpawnedParticles = frame_.totalSpawnedParticles;
    const usize start = handlerUniformStarts_[handler];
    const Span<uint32> uniforms(handlerUniforms_.Data() + start,
                                handlerUniformStarts_[handler + 1] - start);
    scripts_->HandlerPlan(handler).RefillRunUniforms(uniforms, *sources.frame);
    return uniforms;
}

Result<void> PlumeEmitterInstance::RunSpawnedHandlers(int32 eventSpawnStart,
                                                      const PlumeScriptInputSources& sources,
                                                      PlumeEngineEmitterFrame& slot,
                                                      const PlumeVmExecuteOptions& options,
                                                      WorkerScheduler* scheduler) noexcept {
    bool any = false;
    for (const PlumeEventSpawnEntry& entry : eventSpawns_) {
        any = any || entry.count > 0;
    }

    if (!any) {
        return Result<void>::Success();
    }

    // 새 쓰기 버퍼에 지금 행을 모두 복사하고, 처리기·목록 차례로 원소의 새 입자 구간을 처리기에
    // 돌린다. 입력은 원소의 원래 시작, 출력은 앞 원소까지 남은 끝이다(PUD157). 이번 프레임 생성
    // ID는 지우지 않는다.
    const int32 rows = NumParticles();
    if (auto begun = particles_.BeginSimulate(true, false); !begun) {
        return Result<void>::Failure(begun.Error());
    }

    if (auto allocated = particles_.Allocate(rows, true); !allocated) {
        particles_.EndSimulate(false);
        return allocated;
    }

    const bool persistentIds = scripts_->IdColumn() >= 0;
    if (persistentIds) {
        // 처리기가 지나지 않는 앞 행([0, 이벤트 생성 시작))의 ID를 새 표에 옮긴다(PUD157).
        if (auto carried =
                particles_.CarryIds(static_cast<uint32>(scripts_->IdColumn()), eventSpawnStart);
            !carried) {
            particles_.EndSimulate(false);
            return carried;
        }

        if (auto opened = particles_.BeginIdUpdate(0); !opened) {
            particles_.EndSimulate(false);
            return opened;
        }
    }

    int32 end = eventSpawnStart;
    for (const PlumeEventSpawnEntry& entry : eventSpawns_) {
        const usize handler = static_cast<usize>(entry.handler);
        if (entry.count <= 0) {
            continue;
        }

        const PlumeVmDataSetBinding particle =
            particles_.MakeVmBinding(entry.start, end, ParticleBindingInput::Current);
        BindHandler(handler, particle, entry.row);
        const Span<uint32> uniforms = RefillHandlerUniforms(handler, entry.count, sources, slot);
        auto kept = Execute(
            PlumeEmitterFirstHandlerScript + handler, uniforms, bindings_.View(), entry.count,
            PlumeParticleEventRun(static_cast<uint32>(handler), static_cast<uint32>(entry.row)),
            options, scheduler);
        if (!kept) {
            if (persistentIds) {
                particles_.EndIdUpdate();
            }

            particles_.EndSimulate(false);
            return Result<void>::Failure(kept.Error());
        }

        end += kept.Value();
    }

    if (persistentIds) {
        particles_.EndIdUpdate();
    }

    particles_.SetDestinationCount(end);
    particles_.EndSimulate();
    return Result<void>::Success();
}

Result<void> PlumeEmitterInstance::RunEveryParticleHandlers(const PlumeScriptInputSources& sources,
                                                            PlumeEngineEmitterFrame& slot,
                                                            const PlumeVmExecuteOptions& options,
                                                            WorkerScheduler* scheduler) noexcept {
    const PlumeCompiledEmitterData& compiled = scripts_->Compiled();
    const bool persistentIds = scripts_->IdColumn() >= 0;
    for (usize handler = 0; handler < compiled.eventHandlers.Size(); ++handler) {
        const ParticleBuffer* source = grabbed_[handler];
        if (compiled.eventHandlers[handler].mode != PlumeScriptExecutionMode::EveryParticle ||
            source == nullptr) {
            continue;
        }

        // 잡은 버퍼의 행마다 지금 입자 전부에 처리기를 돌린다(maxEventsPerFrame 무시 — UE).
        const int32 events = source->InstanceCount();
        for (int32 row = 0; row < events; ++row) {
            const int32 count = NumParticles();
            if (count == 0) {
                break;
            }

            if (auto begun = particles_.BeginSimulate(true, false); !begun) {
                return Result<void>::Failure(begun.Error());
            }

            if (auto allocated = particles_.Allocate(count); !allocated) {
                particles_.EndSimulate(false);
                return allocated;
            }

            if (persistentIds) {
                if (auto opened = particles_.BeginIdUpdate(0); !opened) {
                    particles_.EndSimulate(false);
                    return opened;
                }
            }

            const PlumeVmDataSetBinding particle =
                particles_.MakeVmBinding(0, 0, ParticleBindingInput::Current);
            BindHandler(handler, particle, row);
            const Span<uint32> uniforms = RefillHandlerUniforms(handler, count, sources, slot);
            auto kept = Execute(
                PlumeEmitterFirstHandlerScript + handler, uniforms, bindings_.View(), count,
                PlumeParticleEventRun(static_cast<uint32>(handler), static_cast<uint32>(row)),
                options, scheduler);
            if (persistentIds) {
                particles_.EndIdUpdate();
            }

            if (!kept) {
                particles_.EndSimulate(false);
                return Result<void>::Failure(kept.Error());
            }

            particles_.SetDestinationCount(kept.Value());
            particles_.EndSimulate();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
