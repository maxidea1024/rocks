#include "ChannelWritePortRuntime.h"

#include "ChannelPortNames.h"
#include "ChannelPortWorld.h"
#include "ChannelWritePortInstanceData.h"
#include "EnginePlumeLog.h"
#include "PlumePortVmShared.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>

// ChannelWritePort 실행 객체와 VM 함수다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.5·12.15.8절 — UE NiagaraDataInterfaceDataChannelWrite.cpp
// InitPerInstanceData·PerInstanceTick·PerInstanceTickPostSimulate·Num·Write·Append).
namespace rocks {

namespace {

namespace names = channel_port;
namespace vm = plume_port_vm;

// 경고 종류 bit다(실행 객체마다 종류마다 한 번).
constexpr uint32 WarnAllocate = 1u << 0;
constexpr uint32 WarnPublish = 1u << 1;

ChannelWritePortInstanceData& WriteStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<ChannelWritePortInstanceData*>(context.UserData());
}

const ChannelWritePortBound& WriteBoundOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const ChannelWritePortBound*>(context.UserData());
}

ChannelPortLookup WriteLookupOf(const ChannelWritePortSettings& settings) noexcept {
    ChannelPortLookup lookup;
    lookup.channel = settings.channel;
    lookup.location = settings.location;
    lookup.overrideLocation = settings.overrideLocation;
    return lookup;
}

// 찾아 둔 자리를 버린다.
void DropTarget(ChannelWritePortInstanceData& state) noexcept {
    state.hasTarget = false;
    state.target = PlumeChannelPortTarget();
}

// 채널 자료 자리를 찾는다. 찾으면 참이다.
bool FindWriteTarget(ChannelWritePortInstanceData& state,
                     const ChannelWritePortSettings& settings) noexcept {
    auto found = ChannelPortFind(*state.instance, WriteLookupOf(settings));
    if (!found) {
        DropTarget(state);
        return false;
    }

    state.target = Move(found.Value());
    state.hasTarget = true;
    return true;
}

ErrorCode WriteNumRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelWritePortInstanceData& state = WriteStateOf(context);
    const int32 allocated = state.active ? static_cast<int32>(state.allocated) : 0;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, allocated);
    }

    return ErrorCode::None;
}

// Write(Emit, Index, 가변 입력 …) → Success다(12.15.5절). 같은 Index를 여러 행이 쓰면 마지막 행이
// 남는다(직렬).
ErrorCode WriteRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelWritePortBound& bound = WriteBoundOf(context);
    ChannelWritePortInstanceData& state = *bound.state;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const bool emit = context.InputInt(0, row) != 0;
        const int32 index = context.InputInt(1, row);
        const bool ok =
            state.active && emit && index >= 0 && static_cast<usize>(index) < state.allocated;
        if (ok) {
            bound.pins.WriteRow(context, row, *state.store, static_cast<usize>(index),
                                state.origin);
            const usize next = static_cast<usize>(index) + 1;
            state.count = next > state.count ? next : state.count;
        }

        const bool success = ok && bound.pins.AllValid();
        context.SetOutputInt(0, row, success ? vm::VmTrue : vm::VmFalse);
    }

    return ErrorCode::None;
}

// Append(Emit, 가변 입력 …) → Success다(12.15.5절). 자리가 모자라면 그 행은 거짓이다(PUD588).
ErrorCode AppendRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelWritePortBound& bound = WriteBoundOf(context);
    ChannelWritePortInstanceData& state = *bound.state;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const bool emit = context.InputInt(0, row) != 0;
        const bool ok = state.active && emit && state.count < state.allocated;
        if (ok) {
            bound.pins.WriteRow(context, row, *state.store, state.count, state.origin);
            ++state.count;
        }

        const bool success = ok && bound.pins.AllValid();
        context.SetOutputInt(0, row, success ? vm::VmTrue : vm::VmFalse);
    }

    return ErrorCode::None;
}

} // namespace

ChannelWritePortRuntime::ChannelWritePortRuntime(Allocator& allocator,
                                                 const ChannelWritePortSettings& settings) noexcept
    : allocator_(&allocator), settings_(settings) {
}

Result<void>
ChannelWritePortRuntime::InitInstance(void* data,
                                      const PlumePortInstanceContext& context) const noexcept {
    ChannelWritePortInstanceData* state =
        ConstructAt<ChannelWritePortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    state->runtime = this;
    // 결합이 가변 핀을 변수에 맞추도록 layout을 먼저 찾는다(못 찾으면 tick이 다시 찾는다).
    if (FindWriteTarget(*state, settings_)) {
        state->layout = state->target.layout;
    }

    return Result<void>::Success();
}

void ChannelWritePortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<ChannelWritePortInstanceData*>(data));
}

bool ChannelWritePortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                           float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    auto& state = *static_cast<ChannelWritePortInstanceData*>(data);
    state.active = false;
    state.count = 0;
    state.allocated = 0;
    state.origin = ChannelPortOrigin(*state.instance);
    // 할 일이 없는 경우(UE ShouldPublish 거짓·채널 빔)다. warmup tick·마지막이 아닌 고정 틱
    // step에도 쓰지 않는다(PUD599, UE bOnlyWriteOnceOnSubticks).
    const bool lastStep = context.stepNumber + 1 >= context.stepCount;
    if (settings_.visibility == PlumeChannelVisibility::None || settings_.channel.IsNull() ||
        context.warmingUp || (settings_.onlyWriteOnceOnSubticks && !lastStep)) {
        return false;
    }

    // 칸이 거짓이어도 낡음은 tick마다 본다(처리기 다시 만듦·자산 바뀜 — 12.15.5절).
    if (!state.hasTarget || settings_.updateDestinationDataEveryTick ||
        !ChannelPortAlive(*state.instance, state.target, false)) {
        if (!FindWriteTarget(state, settings_)) {
            return false;
        }
    }

    // 결합한 함수는 바뀐 layout을 보지 않으므로 이 근원만 다시 초기화한다(9.10.6절).
    if (state.target.layout.Get() != state.layout.Get()) {
        return true;
    }

    if (!state.store) {
        auto made = UniquePtr<PlumeChannelStore>::TryMake(*allocator_, *allocator_, state.layout);
        if (!made) {
            return false;
        }

        state.store = Move(made.Value());
    }

    state.store->Clear();
    // Dynamic은 UE처럼 쓸 수 없다(할당 0 — 12.15.5절).
    const usize wanted = settings_.allocationMode == PlumeChannelAllocationMode::Static
                             ? static_cast<usize>(settings_.allocationCount)
                             : 0;
    if (wanted > 0) {
        if (auto grown = state.store->TryGrow(wanted); !grown) {
            if (TakeFirstWarning(WarnAllocate)) {
                Log::Warning(LogEnginePlume,
                             "Plume data channel writer in system {System} could not allocate "
                             "{Count} elements ({Error}); nothing is written",
                             state.instance->SystemName(), wanted, ErrorCodeName(grown.Error()));
            }

            return false;
        }
    }

    state.allocated = wanted;
    state.active = true;
    return false;
}

bool ChannelWritePortRuntime::TickInstancePostSimulate(void* data,
                                                       const PlumePortInstanceContext& context,
                                                       float deltaSeconds) const noexcept {
    (void)context;
    (void)deltaSeconds;
    auto& state = *static_cast<ChannelWritePortInstanceData*>(data);
    if (!state.active || state.count == 0) {
        return false;
    }

    PlumeChannelSubsystem* channels = ChannelPortSubsystem(*state.instance, false);
    if (channels != nullptr) {
        auto published =
            channels->AppendForPort(state.target, *state.store, state.count, settings_.visibility);
        if (!published && TakeFirstWarning(WarnPublish)) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel writer in system {System} could not publish {Count} "
                         "elements to data channel {Channel} ({Error})",
                         state.instance->SystemName(), state.count, settings_.channel,
                         ErrorCodeName(published.Error()));
        }
    }

    state.count = 0;
    state.active = false;
    return false;
}

Result<PlumeVmBoundExternal> ChannelWritePortRuntime::Bind(const PlumePortBindInfo& info,
                                                           void* data) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr || info.functionVersion != names::FunctionVersion ||
        !info.specifiers.IsEmpty() || !info.variadicOutputs.IsEmpty()) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    auto& state = *static_cast<ChannelWritePortInstanceData*>(data);
    if (info.function == names::Num) {
        if (info.inputCount != 0 || info.outputCount != names::NumOutputs ||
            !info.variadicInputs.IsEmpty()) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        return BindResult::Success(PlumeVmBoundExternal{&WriteNumRows, &state});
    }

    const bool write = info.function == names::Write;
    const bool append = info.function == names::Append;
    if (!write && !append) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const uint32 fixed = write ? names::WriteFixedInputs : names::AppendFixedInputs;
    if (info.outputCount != names::WriteFixedOutputs) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    String key(*allocator_);
    if (auto made = ChannelPinKey(info.variadicInputs, key); !made) {
        return BindResult::Failure(made.Error());
    }

    // 같은 결합은 다시 쓴다(다른 근원의 재초기화가 결합을 모두 다시 만든다 — 9.10.6절).
    for (const UniquePtr<ChannelWritePortBound>& bound : state.bound) {
        if (bound->append == append && bound->pinKey.View() == key.View()) {
            return BindResult::Success(
                PlumeVmBoundExternal{append ? &AppendRows : &WriteRows, bound.Get()});
        }
    }

    auto made = UniquePtr<ChannelWritePortBound>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return BindResult::Failure(made.Error());
    }

    ChannelWritePortBound& bound = *made.Value();
    bound.state = &state;
    bound.append = append;
    bound.pinKey = Move(key);
    String missing(*allocator_);
    auto slots = bound.pins.Build(state.layout.Get(), info.variadicInputs, fixed, missing);
    if (!slots) {
        return BindResult::Failure(slots.Error() == ErrorCode::OutOfMemory ? slots.Error()
                                                                           : ErrorCode::NotFound);
    }

    if (fixed + slots.Value() != info.inputCount) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    // 없는 변수·타입 다름은 결합 때 한 번 알린다(PUD593 — 재초기화 뒤 다시 낸다). 채널을 아직 못
    // 찾았으면 찾은 뒤 재초기화가 다시 맞춘다.
    if (state.layout && !bound.pins.AllValid()) {
        Log::Warning(LogEnginePlume,
                     "Plume data channel writer in system {System} accesses variables that do not "
                     "exist in data channel {Channel}: {Names}",
                     state.instance->SystemName(), settings_.channel, missing.View());
    }

    if (auto pushed = state.bound.TryPushBack(Move(made.Value())); !pushed) {
        return BindResult::Failure(pushed.Error());
    }

    return BindResult::Success(PlumeVmBoundExternal{append ? &AppendRows : &WriteRows, &bound});
}

PlumePortTickGroups ChannelWritePortRuntime::TickGroups(const void* data) const noexcept {
    PlumePortTickGroups groups;
    const auto& state = *static_cast<const ChannelWritePortInstanceData*>(data);
    if (state.hasTarget && state.target.enforce) {
        groups.last = ChannelWriteLastPhase(state.target.finalPhase);
    }

    return groups;
}

bool ChannelWritePortRuntime::TakeFirstWarning(uint32 kind) const noexcept {
    return (warned_.FetchOr<platform::MemoryOrder::Relaxed>(kind) & kind) == 0;
}

} // namespace rocks
