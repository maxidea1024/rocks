#include "ScriptTraceRecorder.h"

#include <Base/Endian.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <ScriptRuntime/ScriptTrace.h>
#include <TraceCapture/TraceCounter.h>
#include <TraceCapture/TraceSession.h>
#include <TraceCapture/TraceWrite.h>

// script trace 채널·형·카운터와 runtime 기록기다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.6절
// g3 — SL 11절).
namespace rocks {

namespace {

inline constexpr LogCategory LogScriptTrace{"ScriptTrace"};

using ScriptLayout = ScriptTraceLayout;

TraceChannel ScriptTraceChannel{ScriptLayout::ChannelName,
                                "Sparks script executions, faults and skips"};

constexpr TraceField ScriptFunctionFields[] = {
    {"runtime", TraceFieldType::UInt32, ScriptLayout::FunctionRuntimeOffset},
    {"function", TraceFieldType::UInt32, ScriptLayout::FunctionIdOffset},
    {"name", TraceFieldType::String, TraceField::Variable},
};

constexpr TraceField ScriptBeginFields[] = {
    {"tick", TraceFieldType::UInt64, ScriptLayout::BeginTickOffset},
    {"runtime", TraceFieldType::UInt32, ScriptLayout::BeginRuntimeOffset},
    {"function", TraceFieldType::UInt32, ScriptLayout::BeginFunctionOffset},
    {"instance", TraceFieldType::UInt64, ScriptLayout::BeginInstanceOffset},
};

constexpr TraceField ScriptEndFields[] = {
    {"tick", TraceFieldType::UInt64, ScriptLayout::EndTickOffset},
    {"runtime", TraceFieldType::UInt32, ScriptLayout::EndRuntimeOffset},
    {"outcome", TraceFieldType::UInt8, ScriptLayout::EndOutcomeOffset},
    {"steps", TraceFieldType::UInt64, ScriptLayout::EndStepsOffset},
};

constexpr TraceField ScriptFaultFields[] = {
    {"tick", TraceFieldType::UInt64, ScriptLayout::FaultTickOffset},
    {"runtime", TraceFieldType::UInt32, ScriptLayout::FaultRuntimeOffset},
    {"function", TraceFieldType::UInt32, ScriptLayout::FaultFunctionOffset},
    {"instance", TraceFieldType::UInt64, ScriptLayout::FaultInstanceOffset},
    {"kind", TraceFieldType::UInt8, ScriptLayout::FaultKindOffset},
    {"address", TraceFieldType::UInt32, ScriptLayout::FaultAddressOffset},
};

constexpr TraceField ScriptSkipFields[] = {
    {"tick", TraceFieldType::UInt64, ScriptLayout::SkipTickOffset},
    {"runtime", TraceFieldType::UInt32, ScriptLayout::SkipRuntimeOffset},
    {"function", TraceFieldType::UInt32, ScriptLayout::SkipFunctionOffset},
    {"instance", TraceFieldType::UInt64, ScriptLayout::SkipInstanceOffset},
    {"reason", TraceFieldType::UInt8, ScriptLayout::SkipReasonOffset},
};

TraceEventType ScriptFunctionType{ScriptLayout::FunctionType, ScriptTraceChannel,
                                  ScriptLayout::FunctionFixedBytes, ScriptFunctionFields,
                                  TraceEventFlags::Definition};
TraceEventType ScriptBeginType{ScriptLayout::BeginType, ScriptTraceChannel,
                               ScriptLayout::BeginFixedBytes, ScriptBeginFields};
TraceEventType ScriptEndType{ScriptLayout::EndType, ScriptTraceChannel, ScriptLayout::EndFixedBytes,
                             ScriptEndFields};
TraceEventType ScriptFaultType{ScriptLayout::FaultType, ScriptTraceChannel,
                               ScriptLayout::FaultFixedBytes, ScriptFaultFields};
TraceEventType ScriptSkipType{ScriptLayout::SkipType, ScriptTraceChannel,
                              ScriptLayout::SkipFixedBytes, ScriptSkipFields};

// 등록 순서다(해제는 역순).
TraceEventType* const ScriptTraceTypes[] = {&ScriptFunctionType, &ScriptBeginType, &ScriptEndType,
                                            &ScriptFaultType, &ScriptSkipType};

// 카운터(g3-D5)다. 값은 process 안 runtime들의 합이다.
TraceCounter ScriptInstancesCounter{"script.instances", TraceCounterKind::Integer};
TraceCounter ScriptSuspendedCounter{"script.suspended", TraceCounterKind::Integer};
TraceCounter ScriptFaultsCounter{"script.faults", TraceCounterKind::Integer};
TraceCounter ScriptSkippedCounter{"script.skipped", TraceCounterKind::Integer};
TraceCounter ScriptUnnamedCounter{"script.functions.unnamed", TraceCounterKind::Integer};

// process 합이다. 수준 값(instance·정지)은 runtime마다 마지막에 더한 값을 기억해 차이만 더하고,
// 누계(fault·건너뜀·이름 없음)는 관찰이 있는 동안 센다.
uint32 NextScriptTraceRuntime = 1;
int64 ScriptInstancesTotal = 0;
int64 ScriptSuspendedTotal = 0;
int64 ScriptFaultsTotal = 0;
int64 ScriptSkippedTotal = 0;
int64 ScriptUnnamedTotal = 0;

template <usize Bytes>
struct ScriptTraceFixed {
    uint8 bytes[Bytes] = {};
};

void PublishScriptCounters() noexcept {
    using platform::MemoryOrder;
    ScriptInstancesCounter.Set(platform::AtomicLoad<MemoryOrder::Relaxed>(&ScriptInstancesTotal));
    ScriptSuspendedCounter.Set(platform::AtomicLoad<MemoryOrder::Relaxed>(&ScriptSuspendedTotal));
    ScriptFaultsCounter.Set(platform::AtomicLoad<MemoryOrder::Relaxed>(&ScriptFaultsTotal));
    ScriptSkippedCounter.Set(platform::AtomicLoad<MemoryOrder::Relaxed>(&ScriptSkippedTotal));
    ScriptUnnamedCounter.Set(platform::AtomicLoad<MemoryOrder::Relaxed>(&ScriptUnnamedTotal));
}

void AddScriptTotal(int64& total, int64 delta) noexcept {
    if (delta != 0) {
        (void)platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&total, delta);
    }
}

} // namespace

Result<void> RegisterScriptTraceTypes(TraceSession& session) noexcept {
    if (auto channel = session.RegisterChannel(ScriptTraceChannel, false); !channel) {
        return channel;
    }

    constexpr usize typeCount = sizeof(ScriptTraceTypes) / sizeof(ScriptTraceTypes[0]);
    for (usize at = 0; at < typeCount; ++at) {
        if (auto registered = session.RegisterEventType(*ScriptTraceTypes[at]); !registered) {
            while (at > 0) {
                --at;
                (void)session.UnregisterEventType(*ScriptTraceTypes[at]);
            }

            (void)session.UnregisterChannel(ScriptTraceChannel);
            return registered;
        }
    }

    return Result<void>::Success();
}

Result<void> UnregisterScriptTraceTypes(TraceSession& session) noexcept {
    constexpr usize typeCount = sizeof(ScriptTraceTypes) / sizeof(ScriptTraceTypes[0]);
    for (usize at = typeCount; at > 0; --at) {
        if (auto type = session.UnregisterEventType(*ScriptTraceTypes[at - 1]); !type) {
            return type;
        }
    }

    return session.UnregisterChannel(ScriptTraceChannel);
}

namespace detail {

bool ScriptTraceEnabled() noexcept {
    return ScriptTraceChannel.IsEnabled();
}

ScriptTraceRecorder::ScriptTraceRecorder(Allocator& allocator) noexcept
    : allocator_(&allocator), runtime_(platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
                                  &NextScriptTraceRuntime, 1u)),
      moduleIndex_(allocator), modules_(allocator) {
}

ScriptTraceRecorder::~ScriptTraceRecorder() noexcept {
    // 조각이 열린 채 소멸하면 상관 칸을 내린다(조각 끝이 오지 않은 계약 위반 — 스택을 지킨다).
    if (pushed_ != CorrelationPushState::None) {
        PopCorrelation(pushed_);
        pushed_ = CorrelationPushState::None;
    }

    Retire();
}

sparks::VmTraceSink ScriptTraceRecorder::Sink() noexcept {
    sparks::VmTraceSink sink;
    sink.context = this;
    sink.segmentBegin = &ScriptTraceRecorder::OnBegin;
    sink.segmentEnd = &ScriptTraceRecorder::OnEnd;
    sink.fault = &ScriptTraceRecorder::OnFault;
    sink.skipped = &ScriptTraceRecorder::OnSkip;
    return sink;
}

void ScriptTraceRecorder::UpdateCounters(const sparks::VmSession& session) noexcept {
    const int64 instances = static_cast<int64>(session.AttachedCount());
    const int64 suspended = static_cast<int64>(session.SuspendedCount());
    AddScriptTotal(ScriptInstancesTotal, instances - reportedInstances_);
    AddScriptTotal(ScriptSuspendedTotal, suspended - reportedSuspended_);
    reportedInstances_ = instances;
    reportedSuspended_ = suspended;
    PublishScriptCounters();
}

void ScriptTraceRecorder::Retire() noexcept {
    AddScriptTotal(ScriptInstancesTotal, -reportedInstances_);
    AddScriptTotal(ScriptSuspendedTotal, -reportedSuspended_);
    reportedInstances_ = 0;
    reportedSuspended_ = 0;
}

ScriptTraceRecorder::ModuleEntry*
ScriptTraceRecorder::FindModule(const sparks::VmLinkedModule& module) noexcept {
    const uint64 key = static_cast<uint64>(reinterpret_cast<uptr>(&module));
    if (const uint32* index = moduleIndex_.Find(key)) {
        return &modules_[*index];
    }

    ModuleEntry fresh(*allocator_);
    fresh.module = &module;
    if (!fresh.functions.TryResize(module.Module().functions.Size()) ||
        !modules_.TryPushBack(static_cast<ModuleEntry&&>(fresh))) {
        return nullptr;
    }

    const uint32 index = static_cast<uint32>(modules_.Size() - 1);
    if (!moduleIndex_.Insert(key, index)) {
        (void)modules_.TryPopBack();
        return nullptr;
    }

    return &modules_[index];
}

uint32 ScriptTraceRecorder::FunctionId(const sparks::VmLinkedModule* module,
                                       uint32 function) noexcept {
    if (module == nullptr || function == sparks::NoBytecodeIndex) {
        return 0;
    }

    ModuleEntry* entry = FindModule(*module);
    if (entry == nullptr || function >= entry->functions.Size()) {
        // 표 할당 실패는 이름 없음으로 기록하고 한 번 알린다(조용히 버리지 않는다).
        if (!allocationWarned_) {
            allocationWarned_ = true;
            Log::Warning(LogScriptTrace,
                         "Sparks script trace could not grow its function table; functions are "
                         "recorded without names (runtime {Runtime})",
                         runtime_);
        }

        AddScriptTotal(ScriptUnnamedTotal, 1);
        return 0;
    }

    FunctionEntry& slot = entry->functions[function];
    if (slot.id == FunctionEntry::Unassigned) {
        slot.id = nextFunction_ <= MaxScriptTraceFunctions ? nextFunction_++ : 0;
    }

    if (slot.id == 0) {
        AddScriptTotal(ScriptUnnamedTotal, 1);
        return 0;
    }

    WriteDefinition(*module, function, slot);
    return slot.id;
}

void ScriptTraceRecorder::WriteDefinition(const sparks::VmLinkedModule& module, uint32 function,
                                          FunctionEntry& entry) noexcept {
    const uint64 serial = TraceCurrentSessionSerial();
    if (entry.serial == serial) {
        return;
    }

    const sparks::BytecodeModule& bytecode = module.Module();
    StringBuilder<256> name(*allocator_);
    if (bytecode.path != sparks::NoBytecodeIndex) {
        (void)name.TryAppend(bytecode.String(bytecode.path));
        (void)name.TryAppendAscii(':');
    }

    (void)name.TryAppend(bytecode.String(bytecode.functions[function].name));
    ScriptTraceFixed<ScriptLayout::FunctionFixedBytes> fixed;
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::FunctionRuntimeOffset, runtime_);
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::FunctionIdOffset, entry.id);
    const TraceVariablePart parts[] = {TraceVariablePart::FromString(name.View())};
    // 기록하지 못했으면(꺼짐·손실) 다음 기록 때 다시 쓴다.
    if (TraceWrite(ScriptFunctionType, fixed, parts) == TraceWriteResult::Recorded) {
        entry.serial = serial;
    }
}

void ScriptTraceRecorder::OnBegin(void* context, uint64 instance,
                                  const sparks::VmLinkedModule& module, uint32 function) noexcept {
    auto& self = *static_cast<ScriptTraceRecorder*>(context);
    const uint32 id = self.FunctionId(&module, function);
    ScriptTraceFixed<ScriptLayout::BeginFixedBytes> fixed;
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::BeginTickOffset,
                              platform::MonotonicTicks());
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::BeginRuntimeOffset, self.runtime_);
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::BeginFunctionOffset, id);
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::BeginInstanceOffset, instance);
    (void)TraceWrite(ScriptBeginType, fixed);

    // 조각 동안 상관 칸(g3-D4): 지금 값을 이어받고 entity를 instance로 둔다. 조각은 겹치지
    // 않는다(VM 실행 문맥 하나).
    CorrelationIds ids;
    (void)CurrentCorrelation(ids);
    ids.entity = instance;
    if (self.pushed_ != CorrelationPushState::None) {
        PopCorrelation(self.pushed_);
    }

    self.pushed_ = PushCorrelation(CorrelationEntry{ids, {}}, false);
}

void ScriptTraceRecorder::OnEnd(void* context, const sparks::VmCallResult* result) noexcept {
    auto& self = *static_cast<ScriptTraceRecorder*>(context);
    ScriptTraceFixed<ScriptLayout::EndFixedBytes> fixed;
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::EndTickOffset,
                              platform::MonotonicTicks());
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::EndRuntimeOffset, self.runtime_);
    fixed.bytes[ScriptLayout::EndOutcomeOffset] =
        result != nullptr ? static_cast<uint8>(result->outcome) : ScriptTraceCallError;
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::EndStepsOffset,
                              result != nullptr ? result->steps : 0);
    (void)TraceWrite(ScriptEndType, fixed);
    if (self.pushed_ != CorrelationPushState::None) {
        PopCorrelation(self.pushed_);
        self.pushed_ = CorrelationPushState::None;
    }
}

void ScriptTraceRecorder::OnFault(void* context, uint64 instance,
                                  const sparks::VmFault& fault) noexcept {
    auto& self = *static_cast<ScriptTraceRecorder*>(context);
    AddScriptTotal(ScriptFaultsTotal, 1);
    const uint32 id = self.FunctionId(fault.module, fault.function);
    ScriptTraceFixed<ScriptLayout::FaultFixedBytes> fixed;
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::FaultTickOffset,
                              platform::MonotonicTicks());
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::FaultRuntimeOffset, self.runtime_);
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::FaultFunctionOffset, id);
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::FaultInstanceOffset, instance);
    fixed.bytes[ScriptLayout::FaultKindOffset] = static_cast<uint8>(fault.kind);
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::FaultAddressOffset, fault.address);
    (void)TraceWrite(ScriptFaultType, fixed);
}

void ScriptTraceRecorder::OnSkip(void* context, uint64 instance, sparks::VmTraceSkip reason,
                                 const sparks::VmLinkedModule* module, uint32 function) noexcept {
    auto& self = *static_cast<ScriptTraceRecorder*>(context);
    AddScriptTotal(ScriptSkippedTotal, 1);
    const uint32 id = self.FunctionId(module, function);
    ScriptTraceFixed<ScriptLayout::SkipFixedBytes> fixed;
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::SkipTickOffset,
                              platform::MonotonicTicks());
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::SkipRuntimeOffset, self.runtime_);
    StoreLittleEndian<uint32>(fixed.bytes + ScriptLayout::SkipFunctionOffset, id);
    StoreLittleEndian<uint64>(fixed.bytes + ScriptLayout::SkipInstanceOffset, instance);
    fixed.bytes[ScriptLayout::SkipReasonOffset] = static_cast<uint8>(reason);
    (void)TraceWrite(ScriptSkipType, fixed);
}

} // namespace detail

} // namespace rocks
