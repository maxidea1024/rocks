#include "PlumeAllocator.h"
#include "PlumeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEmitterScripts.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortLimits.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortRuntime.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeSimulationHost.h>
#include <Plume/PlumeSystemBatch.h>
#include <PlumeVm/PlumeVmExternal.h>

// 묶음의 포트 실행이다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.3–9.10.6·9.10.8절): 포트 테이블, 인스턴스 포트 데이터 수명, 결합(이미터 스크립트·시스템
// 스크립트 인스턴스별), tick 전후, User 포트 바꾸기, tick 그룹.
namespace rocks {
namespace {

// 근원 하나의 블록 안 자리 크기다(16 byte 정렬 — 9.10.4절).
uint64 AlignedPortSize(uint32 size) noexcept {
    constexpr uint64 Mask = PlumePortInstanceDataAlignment - 1;
    return (static_cast<uint64>(size) + Mask) & ~Mask;
}

PlumePortBindInfo MakeBindInfo(const PlumeCompiledExternalData& external,
                               const PlumeVmExternalDecl& decl) noexcept {
    PlumePortBindInfo info;
    info.function = external.function.View();
    info.functionVersion = external.functionVersion;
    info.specifiers = external.specifiers.View();
    info.inputCount = decl.inputCount;
    info.outputCount = decl.outputCount;
    info.variadicInputs = external.variadicInputs.View();
    info.variadicOutputs = external.variadicOutputs.View();
    return info;
}

} // namespace

Result<void> PlumeSystemBatch::InitializePorts(Span<const PlumePortRuntime* const> ports) noexcept {
    const PlumeCompiledSystemData& data = *compiled_;
    if (ports.Size() != data.portSources.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = ports_.TryReserve(ports.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = portSources_.TryReserve(ports.Size()); !reserved) {
        return reserved;
    }

    uint64 offset = 0;
    usize users = 0;
    usize collections = 0;
    for (usize index = 0; index < ports.Size(); ++index) {
        const PlumeCompiledPortSourceData& compiledSource = data.portSources[index];
        const PlumePortClassDesc* desc = PlumePortRegistry::Find(compiledSource.type);
        if (desc == nullptr) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        // Object 근원은 실행 객체가 있고 User·Collection 근원 자리는 비어 있다(인스턴스
        // userPorts·묶인 컬렉션 저장소가 준다 — 12.12.6절).
        const bool user = compiledSource.kind == PlumePortSourceKind::User;
        const bool collection = compiledSource.kind == PlumePortSourceKind::Collection;
        if ((user || collection) != (ports[index] == nullptr)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PortSource source;
        source.offset = static_cast<uint32>(offset);
        source.size = desc->instanceDataSize;
        source.runtime = desc->runtime;
        source.userIndex = user ? static_cast<int32>(users++) : NoUserIndex;
        if (collection) {
            // 같은 이름(Name 규칙)·타입의 컬렉션 매개변수다(형식 읽기가 있음을 보였다 — 12.11.7절).
            for (usize read = 0; read < data.collectionParameters.Size(); ++read) {
                const PlumeCompiledCollectionParameterData& parameter =
                    data.collectionParameters[read];
                if (parameter.type == compiledSource.type &&
                    NameTextEquals(parameter.name.View(), compiledSource.name.View())) {
                    source.collectionRead = static_cast<int32>(read);
                    break;
                }
            }

            if (source.collectionRead == NoUserIndex) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            source.collectionIndex = static_cast<int32>(collections++);
        }
        offset += AlignedPortSize(source.size);
        if (offset > NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        portPreTick_ =
            portPreTick_ || HasPlumePortRuntimeFlag(source.runtime, PlumePortRuntimeFlags::PreTick);
        portPostTick_ = portPostTick_ ||
                        HasPlumePortRuntimeFlag(source.runtime, PlumePortRuntimeFlags::PostTick);
        portFrameEnd_ = portFrameEnd_ ||
                        HasPlumePortRuntimeFlag(source.runtime, PlumePortRuntimeFlags::FrameEnd);
        portSpawnSources_ = portSpawnSources_ || HasPlumePortRuntimeFlag(source.runtime,
                                                             PlumePortRuntimeFlags::SpawnRequests);
        (void)ports_.TryPushBack(ports[index]); // 위에서 자리를 잡았다
        (void)portSources_.TryPushBack(source); // 위에서 자리를 잡았다
    }

    portBlockSize_ = static_cast<uint32>(offset);
    userPortCount_ = users;
    collectionPortCount_ = collections;
    if (auto spawn = InitializeSystemPortCalls(data.systemSpawn, spawnProgram_, true,
                                               spawnExternals_, spawnPortCalls_);
        !spawn) {
        return spawn;
    }

    return InitializeSystemPortCalls(data.systemUpdate, updateProgram_, false, updateExternals_,
                                     updatePortCalls_);
}

Result<void> PlumeSystemBatch::InitializeSystemPortCalls(const PlumeCompiledScriptData& script,
                                                         const PlumeVmProgram& program, bool spawn,
                                                         Array<PlumeVmBoundExternal>& externals,
                                                         Array<PortCall>& calls) noexcept {
    // 서술 배열은 여기서 한 번 크기를 정한다(원소 주소가 결합 userData다).
    const usize count = program.ExternalCount();
    if (auto resized = externals.TryResize(count); !resized) {
        return resized;
    }

    if (auto resized = calls.TryResize(count); !resized) {
        return resized;
    }

    for (uint32 decl = 0; decl < count; ++decl) {
        const PlumeCompiledExternalData& external = script.externals[decl];
        const uint32 source = script.ports[external.port].source;
        const PortSource& entry = portSources_[source];
        calls[decl].spawn = spawn;
        calls[decl].decl = decl;
        // UE NeedsPerInstanceBinding: User 근원이거나 인스턴스 데이터가 있으면 인스턴스별이다.
        // Collection 근원도 인스턴스가 묶은 저장소의 실행 객체라 늘 인스턴스별이다(데이터가 0이어도
        // 공유 자리는 null — 12.12.6절).
        if (entry.userIndex != NoUserIndex || entry.collectionIndex != NoUserIndex ||
            entry.size > 0) {
            externals[decl] = PlumeVmBoundExternal{&CallInstancePort, &calls[decl]};
            continue;
        }

        auto bound = ports_[source]->Bind(MakeBindInfo(external, program.External(decl)), nullptr);
        const ErrorCode error = !bound                              ? bound.Error()
                                : bound.Value().function == nullptr ? ErrorCode::InvalidArgument
                                                                    : ErrorCode::None;
        if (error != ErrorCode::None) {
            Log::Error(LogPlume,
                       "Plume port function {Function} of system {System} could not bind ({Error})",
                       external.function.View(), name_.View(), StringView(ErrorCodeName(error)));
            return Result<void>::Failure(error);
        }

        externals[decl] = bound.Value();
    }

    return Result<void>::Success();
}

Result<void>
PlumeSystemBatch::CheckUserPorts(Span<const PlumePortRuntime* const> userPorts) const noexcept {
    if (userPorts.Size() != userPortCount_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PlumePortRuntime* runtime : userPorts) {
        if (runtime == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void>
PlumeSystemBatch::PrepareInstancePorts(PlumeSystemInstance& instance,
                                       Span<const PlumePortRuntime* const> userPorts) noexcept {
    if (auto checked = CheckUserPorts(userPorts); !checked) {
        return checked;
    }

    // 칸은 여기서 한 번 잡는다(초기화·바꾸기·결합 재설정이 할당 없이 쓴다 — 이미터 결합 테이블만
    // 이미터를 다시 만들 때 잡는다).
    if (auto resized = instance.userPorts_.TryResize(userPorts.Size()); !resized) {
        return resized;
    }

    if (auto resized = instance.portInitUserPorts_.TryResize(userPorts.Size()); !resized) {
        return resized;
    }

    if (auto resized = instance.collectionPorts_.TryResize(collectionPortCount_); !resized) {
        return resized;
    }

    if (auto resized = instance.portInitCollectionPorts_.TryResize(collectionPortCount_);
        !resized) {
        return resized;
    }

    if (auto resized = instance.portLive_.TryResize(portSources_.Size()); !resized) {
        return resized;
    }

    if (auto resized = instance.spawnPortBindings_.TryResize(spawnExternals_.Size()); !resized) {
        return resized;
    }

    if (auto resized = instance.updatePortBindings_.TryResize(updateExternals_.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < userPorts.Size(); ++index) {
        instance.userPorts_[index] = userPorts[index];
    }

    CollectCollectionPorts(instance);
    if (portBlockSize_ > 0) {
        auto block =
            detail::PlumeAllocator().Allocate(portBlockSize_, PlumePortInstanceDataAlignment);
        if (!block) {
            return Result<void>::Failure(block.Error());
        }

        instance.portBlock_ = block.Value();
    }

    return Result<void>::Success();
}

const PlumePortRuntime*
PlumeSystemBatch::PortRuntime(uint32 source, const PlumeSystemInstance& instance) const noexcept {
    const PortSource& entry = portSources_[source];
    if (entry.userIndex != NoUserIndex) {
        return instance.portInitUserPorts_[static_cast<usize>(entry.userIndex)];
    }

    if (entry.collectionIndex != NoUserIndex) {
        return instance.portInitCollectionPorts_[static_cast<usize>(entry.collectionIndex)];
    }

    return ports_[source];
}

void PlumeSystemBatch::CollectCollectionPorts(PlumeSystemInstance& instance) const noexcept {
    if (instance.collectionPorts_.Size() != collectionPortCount_) {
        return;
    }

    for (const PortSource& entry : portSources_) {
        if (entry.collectionIndex == NoUserIndex) {
            continue;
        }

        // 읽기 풀이가 DataPort 매개변수의 실행 객체가 있음을 보였다(PlumeResolveCollectionReads).
        const PlumeCollectionRead& read =
            instance.collectionReads_[static_cast<usize>(entry.collectionRead)];
        instance.collectionPorts_[static_cast<usize>(entry.collectionIndex)] =
            instance.collections_[static_cast<usize>(read.store)]->PortRuntimeAt(read.objectSlot);
    }
}

bool PlumeSystemBatch::PortSourceChanged(const PlumeSystemInstance& instance,
                                         const PortSource& entry) const noexcept {
    if (entry.userIndex != NoUserIndex) {
        const usize user = static_cast<usize>(entry.userIndex);
        return instance.userPorts_[user] != instance.portInitUserPorts_[user];
    }

    if (entry.collectionIndex != NoUserIndex) {
        const usize collection = static_cast<usize>(entry.collectionIndex);
        return instance.collectionPorts_[collection] !=
               instance.portInitCollectionPorts_[collection];
    }

    return false;
}

void PlumeSystemBatch::RecordInitPorts(PlumeSystemInstance& instance) noexcept {
    for (usize index = 0; index < instance.userPorts_.Size(); ++index) {
        instance.portInitUserPorts_[index] = instance.userPorts_[index];
    }

    for (usize index = 0; index < instance.collectionPorts_.Size(); ++index) {
        instance.portInitCollectionPorts_[index] = instance.collectionPorts_[index];
    }
}

void* PlumeSystemBatch::PortData(const PlumeSystemInstance& instance,
                                 uint32 source) const noexcept {
    const PortSource& entry = portSources_[source];
    if (entry.size == 0) {
        return nullptr;
    }

    return static_cast<uint8*>(instance.portBlock_) + entry.offset;
}

PlumePortDeferredCalls& PlumeSystemBatch::DeferredCalls() noexcept {
    if (host_ != nullptr) {
        return host_->DeferredCalls();
    }

    return externalDeferred_ != nullptr ? *externalDeferred_ : ownDeferred_;
}

PlumePortInstanceContext PlumeSystemBatch::PortContext(PlumeSystemInstance& instance,
                                                       uint32 source) const noexcept {
    PlumePortInstanceContext context;
    context.instance = &instance;
    context.compiled = compiled_;
    context.source = source;
    context.emitterFixedBounds = instance.emitterRuntimeFixedBounds_.View();
    context.stepNumber = step_.number;
    context.stepCount = step_.count;
    context.warmingUp = instance.warmingUp_ > 0;
    return context;
}

bool PlumeSystemBatch::InitInstancePorts(PlumeSystemInstance& instance) noexcept {
    // 초기화에 쓴 User·Collection 실행 객체를 기록한다(해제는 늘 이 기록으로 — 9.10.3절).
    RecordInitPorts(instance);

    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (!InitPortSource(instance, source)) {
            ReleaseInstancePorts(instance);
            return false;
        }
    }

    instance.portsReady_ = true;
    if (!BindInstancePorts(instance)) {
        ReleaseInstancePorts(instance);
        return false;
    }

    return true;
}

bool PlumeSystemBatch::InitPortSource(PlumeSystemInstance& instance, uint32 source) noexcept {
    void* data = PortData(instance, source);
    if (data != nullptr) {
        platform::MemorySet(data, 0, portSources_[source].size);
    }

    const PlumePortRuntime* runtime = PortRuntime(source, instance);
    if (auto initialized = runtime->InitInstance(data, PortContext(instance, source));
        !initialized) {
        Log::Error(LogPlume,
                   "Plume port {Index} of system {System} could not initialize ({Error}); the "
                   "instance completes",
                   source, name_.View(), StringView(ErrorCodeName(initialized.Error())));
        return false;
    }

    instance.portLive_[source] = 1;
    return true;
}

bool PlumeSystemBatch::BindInstancePorts(PlumeSystemInstance& instance) noexcept {
    // 이미터의 결합 테이블이 스크립트 수·스크립트마다 외부 함수 수와 같다(다시 잡지 않아도 된다).
    const auto tablesSized = [](const PlumeEmitterInstance& emitter,
                                const PlumeEmitterScripts& scripts) noexcept {
        if (emitter.portBindings_.Size() != scripts.ScriptCount()) {
            return false;
        }

        for (usize script = 0; script < scripts.ScriptCount(); ++script) {
            if (emitter.portBindings_[script].Size() != scripts.Program(script).ExternalCount()) {
                return false;
            }
        }

        return true;
    };

    // 이미터 스크립트(UE FNiagaraScriptExecutionContext::FunctionTable): 스크립트마다 선언 차례다.
    for (usize index = 0; index < instance.emitters_.Size(); ++index) {
        PlumeEmitterInstance& emitter = *instance.emitters_[index];
        const PlumeEmitterScripts* scripts = EmitterScripts(index);
        if (scripts == nullptr) {
            emitter.portBindings_.Clear();
            continue;
        }

        // 테이블은 이미터를 새로 만들었을 때만 잡는다(9.10.4절). 다시 결합(tick 재초기화·User 포트
        // 바꾸기)은 크기가 같은 테이블에 덮어쓴다.
        if (!tablesSized(emitter, *scripts)) {
            emitter.portBindings_.Clear();
            for (usize script = 0; script < scripts->ScriptCount(); ++script) {
                auto table = emitter.portBindings_.TryEmplaceBack(detail::PlumeAllocator());
                const bool sized =
                    table && table.Value()->TryResize(scripts->Program(script).ExternalCount());
                if (!sized) {
                    Log::Error(LogPlume,
                               "Plume port functions of system {System} could not bind ({Error}); "
                               "the instance completes",
                               name_.View(), StringView(ErrorCodeName(ErrorCode::OutOfMemory)));
                    return false;
                }
            }
        }

        for (usize script = 0; script < scripts->ScriptCount(); ++script) {
            const PlumeVmProgram& program = scripts->Program(script);
            Array<PlumeVmBoundExternal>& table = emitter.portBindings_[script];
            for (uint32 decl = 0; decl < program.ExternalCount(); ++decl) {
                auto bound = BindPortExternal(instance, scripts->Script(script), program, decl);
                if (!bound) {
                    return false;
                }

                table[decl] = bound.Value();
            }
        }
    }

    // 시스템 스크립트 인스턴스별 결합(UE PerInstanceDIFunctions) — 공유 결합 자리는 비워 둔다.
    const PlumeCompiledSystemData& data = *compiled_;
    for (uint32 decl = 0; decl < spawnExternals_.Size(); ++decl) {
        if (spawnExternals_[decl].function != &CallInstancePort) {
            continue;
        }

        auto bound = BindPortExternal(instance, data.systemSpawn, spawnProgram_, decl);
        if (!bound) {
            return false;
        }

        instance.spawnPortBindings_[decl] = bound.Value();
    }

    for (uint32 decl = 0; decl < updateExternals_.Size(); ++decl) {
        if (updateExternals_[decl].function != &CallInstancePort) {
            continue;
        }

        auto bound = BindPortExternal(instance, data.systemUpdate, updateProgram_, decl);
        if (!bound) {
            return false;
        }

        instance.updatePortBindings_[decl] = bound.Value();
    }

    return true;
}

Result<PlumeVmBoundExternal>
PlumeSystemBatch::BindPortExternal(PlumeSystemInstance& instance,
                                   const PlumeCompiledScriptData& script,
                                   const PlumeVmProgram& program, uint32 decl) noexcept {
    const PlumeCompiledExternalData& external = script.externals[decl];
    const uint32 source = script.ports[external.port].source;
    const PlumePortRuntime* runtime = PortRuntime(source, instance);
    auto bound =
        runtime->Bind(MakeBindInfo(external, program.External(decl)), PortData(instance, source));
    const ErrorCode error = !bound                              ? bound.Error()
                            : bound.Value().function == nullptr ? ErrorCode::InvalidArgument
                                                                : ErrorCode::None;
    if (error != ErrorCode::None) {
        Log::Error(LogPlume,
                   "Plume port function {Function} of system {System} could not bind ({Error}); "
                   "the instance completes",
                   external.function.View(), name_.View(), StringView(ErrorCodeName(error)));
        return Result<PlumeVmBoundExternal>::Failure(error);
    }

    return bound;
}

void PlumeSystemBatch::ReleaseInstancePorts(PlumeSystemInstance& instance) noexcept {
    // 초기화한 근원만 역순으로 해제한다(User 근원은 초기화 기록의 객체 — 9.10.4절).
    for (usize index = instance.portLive_.Size(); index > 0; --index) {
        const uint32 source = static_cast<uint32>(index - 1);
        if (instance.portLive_[source] == 0) {
            continue;
        }

        const PlumePortRuntime* runtime = PortRuntime(source, instance);
        runtime->DestroyInstance(PortData(instance, source), PortContext(instance, source));
        instance.portLive_[source] = 0;
    }

    for (UniquePtr<PlumeEmitterInstance>& emitter : instance.emitters_) {
        emitter->portBindings_.Clear();
    }

    for (PlumeVmBoundExternal& bound : instance.spawnPortBindings_) {
        bound = PlumeVmBoundExternal{};
    }

    for (PlumeVmBoundExternal& bound : instance.updatePortBindings_) {
        bound = PlumeVmBoundExternal{};
    }

    for (const PlumePortRuntime*& runtime : instance.portInitUserPorts_) {
        runtime = nullptr;
    }

    for (const PlumePortRuntime*& runtime : instance.portInitCollectionPorts_) {
        runtime = nullptr;
    }

    instance.portsReady_ = false;
}

bool PlumeSystemBatch::TickInstancePorts(PlumeSystemInstance& instance, float deltaTime,
                                         bool post) noexcept {
    if (!instance.portsReady_) {
        return true;
    }

    const PlumePortRuntimeFlags flag =
        post ? PlumePortRuntimeFlags::PostTick : PlumePortRuntimeFlags::PreTick;
    bool rebind = false;
    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (!HasPlumePortRuntimeFlag(portSources_[source].runtime, flag)) {
            continue;
        }

        const PlumePortRuntime* runtime = PortRuntime(source, instance);
        void* data = PortData(instance, source);
        PlumePortInstanceContext context = PortContext(instance, source);
        context.deferred = post ? &DeferredCalls() : nullptr;
        const bool reinitialize = post ? runtime->TickInstancePostSimulate(data, context, deltaTime)
                                       : runtime->TickInstance(data, context, deltaTime);
        if (!reinitialize) {
            continue;
        }

        // UE TickDataInterfaces: 그 근원만 Destroy 뒤 Init, 결합은 모두 다시 만든다.
        runtime->DestroyInstance(data, context);
        instance.portLive_[source] = 0;
        if (!InitPortSource(instance, source)) {
            return false;
        }

        rebind = true;
    }

    return !rebind || BindInstancePorts(instance);
}

void PlumeSystemBatch::CollectPortSpawns() noexcept {
    for (PlumeSystemInstance* instance : running_) {
        for (const UniquePtr<PlumeEmitterInstance>& emitter : instance->emitters_) {
            emitter->portSpawns_.Clear();
        }
    }

    if (!portSpawnSources_) {
        return;
    }

    for (PlumeSystemInstance* instance : running_) {
        if (!instance->portsReady_ || instance->actual_ == PlumeExecutionState::Complete ||
            instance->actual_ == PlumeExecutionState::Disabled) {
            continue;
        }

        for (usize slot = 0; slot < instance->emitters_.Size(); ++slot) {
            PlumeEmitterInstance& emitter = *instance->emitters_[slot];
            if (emitter.IsComplete()) {
                continue;
            }

            for (uint32 source = 0; source < portSources_.Size(); ++source) {
                if (!HasPlumePortRuntimeFlag(portSources_[source].runtime,
                                             PlumePortRuntimeFlags::SpawnRequests) ||
                    instance->portLive_[source] == 0) {
                    continue;
                }

                const PlumePortRuntime* runtime = PortRuntime(source, *instance);
                auto appended =
                    runtime->AppendSpawns(PortData(*instance, source), PortContext(*instance, source),
                                          static_cast<int32>(slot), emitter.portSpawns_);
                if (!appended) {
                    emitter.portSpawns_.Clear();
                    Log::Error(LogPlume,
                               "Plume system {System} dropped the port spawns of emitter {Emitter} "
                               "this step ({Error})",
                               name_.View(), static_cast<int32>(slot),
                               StringView(ErrorCodeName(appended.Error())));
                    break;
                }
            }
        }
    }
}

void PlumeSystemBatch::PortSpawnSink::BeginPortSpawnRun(const PlumePortSpawnEntry* entry) noexcept {
    const int64 source = entry != nullptr ? static_cast<int64>(entry->source) : source_;
    source_ = entry != nullptr ? source : -1;
    if (source < 0 || static_cast<usize>(source) >= batch_->portSources_.Size() ||
        instance_->portLive_[static_cast<usize>(source)] == 0) {
        return;
    }

    const uint32 index = static_cast<uint32>(source);
    const PlumePortRuntime* runtime = batch_->PortRuntime(index, *instance_);
    runtime->BeginSpawnRun(batch_->PortData(*instance_, index), emitter_, entry);
}

void PlumeSystemBatch::FrameEndInstancePorts(PlumeSystemInstance& instance) noexcept {
    // 완료·Disabled면 포트 데이터를 놓았다(portsReady_ 거짓).
    if (instance.removed_ || !instance.portsReady_) {
        return;
    }

    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (!HasPlumePortRuntimeFlag(portSources_[source].runtime,
                                     PlumePortRuntimeFlags::FrameEnd) ||
            instance.portLive_[source] == 0) {
            continue;
        }

        const PlumePortRuntime* runtime = PortRuntime(source, instance);
        runtime->FrameEndInstance(PortData(instance, source), PortContext(instance, source));
    }
}

void PlumeSystemBatch::RunPortFrameEnd() noexcept {
    if (disabled_ || !portFrameEnd_) {
        return;
    }

    // 한 인스턴스의 프레임 끝 일은 자기 데이터만 바꾸므로 목록 차례와 결과는 무관하다.
    Array<PlumeSystemInstance*>* const lists[] = {&running_, &pending_, &paused_, &pendingPaused_};
    for (Array<PlumeSystemInstance*>* list : lists) {
        for (PlumeSystemInstance* instance : *list) {
            FrameEndInstancePorts(*instance);
        }
    }
}

bool PlumeSystemBatch::TickPorts(float deltaTime, bool post) noexcept {
    if (!(post ? portPostTick_ : portPreTick_)) {
        return true;
    }

    // 실패한 인스턴스는 반복이 끝난 뒤 끝낸다(반복 중 행을 지우지 않는다 — 9.10.6절).
    portFailed_.Clear();
    if (auto reserved = portFailed_.TryReserve(running_.Size() + pending_.Size()); !reserved) {
        Disable("could not grow the instance list", reserved.Error());
        return false;
    }

    for (PlumeSystemInstance* instance : running_) {
        if (!TickInstancePorts(*instance, deltaTime, post)) {
            (void)portFailed_.TryPushBack(instance); // 위에서 자리를 잡았다
        }
    }

    if (!post) {
        for (PlumeSystemInstance* instance : pending_) {
            if (!TickInstancePorts(*instance, deltaTime, post)) {
                (void)portFailed_.TryPushBack(instance); // 위에서 자리를 잡았다
            }
        }
    }

    for (PlumeSystemInstance* instance : portFailed_) {
        if (!FinishPortFailure(*instance)) {
            portFailed_.Clear();
            return false;
        }
    }

    portFailed_.Clear();
    return true;
}

bool PlumeSystemBatch::FinishPortFailure(PlumeSystemInstance& instance) noexcept {
    if (!LeaveLists(instance)) {
        return false; // 행 지우기 실패 — 묶음 Disabled로 모든 인스턴스를 마무리했다
    }

    FinishInstance(instance, true);
    return true;
}

void PlumeSystemBatch::SetPortCallRows(bool spawn, int32 firstRow) noexcept {
    for (PortCall& call : spawn ? spawnPortCalls_ : updatePortCalls_) {
        call.rows = running_.Data();
        call.firstRow = firstRow;
    }
}

ErrorCode PlumeSystemBatch::CallInstancePort(const PlumeVmExternalContext& context) noexcept {
    // 실행 행 r(= StartRow() + chunk 행)의 인스턴스는 rows[firstRow + r]이다(9.10.5절 — 행 =
    // 인스턴스).
    const PortCall& call = *static_cast<const PortCall*>(context.UserData());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const PlumeSystemInstance& instance = *call.rows[call.firstRow + context.StartRow() + row];
        const Array<PlumeVmBoundExternal>& table =
            call.spawn ? instance.spawnPortBindings_ : instance.updatePortBindings_;
        if (const ErrorCode error = PlumeVmCallRows(context, row, 1, table[call.decl]);
            error != ErrorCode::None) {
            return error;
        }
    }

    return ErrorCode::None;
}

PlumeSystemBatch::UserPortRefresh
PlumeSystemBatch::PlanUserPortRefresh(const PlumeSystemInstance& instance) const noexcept {
    UserPortRefresh plan = UserPortRefresh::None;
    for (const PortSource& entry : portSources_) {
        if (!PortSourceChanged(instance, entry)) {
            continue;
        }

        if (!HasPlumePortRuntimeFlag(entry.runtime, PlumePortRuntimeFlags::RefreshInPlace)) {
            return UserPortRefresh::Replace;
        }

        plan = UserPortRefresh::InPlace;
    }

    return plan;
}

bool PlumeSystemBatch::RefreshUserPortsInPlace(PlumeSystemInstance& instance) noexcept {
    // 바뀐 근원을 기록 객체로 해제한다(portsReady_면 모든 근원이 살아 있다 — 해제한 근원만 0이
    // 된다).
    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (!PortSourceChanged(instance, portSources_[source]) || instance.portLive_[source] == 0) {
            continue;
        }

        const PlumePortRuntime* runtime = PortRuntime(source, instance);
        runtime->DestroyInstance(PortData(instance, source), PortContext(instance, source));
        instance.portLive_[source] = 0;
    }

    RecordInitPorts(instance);

    // 해제한 근원만 새 객체로 초기화한다(재초기화 요청과 같은 본체 — 9.10.6절).
    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (instance.portLive_[source] != 0) {
            continue;
        }

        if (!InitPortSource(instance, source)) {
            return false;
        }
    }

    return BindInstancePorts(instance);
}

Result<void> PlumeSystemBatch::SetInstanceUserPorts(PlumeSystemInstance& instance,
                                                    Span<const PlumePortRuntime* const> userPorts,
                                                    PlumeUserPortChange change) noexcept {
    if (auto checked = CheckUserPorts(userPorts); !checked) {
        return checked;
    }

    if (instance.removed_ || disabled_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 칸은 AddInstance가 잡았다(같은 수 — 할당 없이 바꾼다).
    for (usize index = 0; index < userPorts.Size(); ++index) {
        instance.userPorts_[index] = userPorts[index];
    }

    return ApplyPortChange(instance, change);
}

Result<void> PlumeSystemBatch::ApplyPortChange(PlumeSystemInstance& instance,
                                               PlumeUserPortChange change) noexcept {
    using State = PlumeSystemInstanceState;
    // 포트 데이터가 없으면(Inactive·Complete·Disabled) 다음 활성의 결합 재설정이 새 객체로
    // 초기화한다.
    if (!instance.portsReady_) {
        return Result<void>::Success();
    }

    // 값만 바꿨으면 바뀐 근원을 본다(9.13.5절): 없으면 그대로, 모두 RefreshInPlace면 그 근원만
    // 제자리에서(실패는 일시정지 자리와 같은 길), 아니면 Replace와 같다.
    if (change == PlumeUserPortChange::ValuesOnly) {
        const UserPortRefresh plan = PlanUserPortRefresh(instance);
        if (plan == UserPortRefresh::None) {
            return Result<void>::Success();
        }

        if (plan == UserPortRefresh::InPlace) {
            if (!RefreshUserPortsInPlace(instance)) {
                (void)FinishPortFailure(instance);
                DispatchNotifications();
            }

            return Result<void>::Success();
        }
    }

    // 일시정지 인스턴스는 그 자리에서 포트만 다시 만든다(목록·상태·나이는 그대로 — 9.10.3절 표).
    if (instance.state_ == State::Paused || instance.state_ == State::PendingSpawnPaused) {
        ReleaseInstancePorts(instance);
        if (!InitInstancePorts(instance)) {
            (void)FinishPortFailure(instance);
            DispatchNotifications();
        }

        return Result<void>::Success();
    }

    // 실행·생성 대기는 UE override 변경과 같이 ReInit 재설정이다(warmup이면 solo 묶음으로 옮겨 돌
    // 수 있다 — 뒤처리는 인스턴스가 있는 묶음이 한다).
    Result<void> reset = ResetInstance(instance, PlumeResetMode::ReInit);
    PlumeSystemBatch& owner = *instance.batch_;
    if (!reset && !instance.removed_) {
        // 결합 재설정 전 실패면 인스턴스는 아직 옛 데이터로 목록에 있다: 끝내고(기록으로 해제)
        // 오류를 돌려준다. BuildEmitters 실패는 이미 Disabled이고 해제했다.
        if (instance.state_ != State::None) {
            (void)owner.FinishPortFailure(instance);
        }

        owner.ReleaseInstancePorts(instance);
    }

    owner.DispatchNotifications();
    return reset;
}

Result<PlumeUserPortView>
PlumeSystemBatch::InstanceUserPortData(const PlumeSystemInstance& instance,
                                       uint32 userIndex) const noexcept {
    if (userIndex >= instance.userPorts_.Size()) {
        return Result<PlumeUserPortView>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (portSources_[source].userIndex != static_cast<int32>(userIndex)) {
            continue;
        }

        const PlumePortClassDesc* desc =
            PlumePortRegistry::Find(compiled_->portSources[source].type);
        PlumeUserPortView view;
        view.objectType = desc != nullptr ? desc->objectType : TypeId{};
        if (instance.portsReady_) {
            view.runtime = instance.portInitUserPorts_[userIndex];
            view.data = PortData(instance, source);
        } else {
            view.runtime = instance.userPorts_[userIndex];
        }

        return Result<PlumeUserPortView>::Success(view);
    }

    // User 칸 수는 User 근원 수와 같다(PrepareInstancePorts).
    return Result<PlumeUserPortView>::Failure(ErrorCode::InvalidArgument);
}

PlumePortTickGroups
PlumeSystemBatch::InstancePortTickGroups(const PlumeSystemInstance& instance) const noexcept {
    PlumePortTickGroups result;
    if (!instance.portsReady_) {
        return result;
    }

    for (uint32 source = 0; source < portSources_.Size(); ++source) {
        if (!HasPlumePortRuntimeFlag(portSources_[source].runtime,
                                     PlumePortRuntimeFlags::TickGroups)) {
            continue;
        }

        const PlumePortRuntime* runtime = PortRuntime(source, instance);
        const PlumePortTickGroups groups = runtime->TickGroups(PortData(instance, source));
        result.first = groups.first > result.first ? groups.first : result.first;
        result.last = groups.last < result.last ? groups.last : result.last;
    }

    return result;
}

} // namespace rocks
