#include "ChannelReadPortRuntime.h"

#include "ChannelPortNames.h"
#include "ChannelPortWorld.h"
#include "ChannelReadPortInstanceData.h"
#include "EnginePlumeLog.h"
#include "PlumePortVmShared.h"
#include "PlumePortWorld.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeChannelData.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>

// ChannelReadPort 실행 객체와 VM 함수다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.6·12.15.8절 — UE NiagaraDataInterfaceDataChannelRead.cpp
// InitPerInstanceData·PerInstanceTick·Num·Read·Consume).
namespace rocks {

namespace {

namespace names = channel_port;
namespace vm = plume_port_vm;

// 경고 종류 bit다(실행 객체마다 종류마다 한 번).
constexpr uint32 WarnPrevious = 1u << 0;
constexpr uint32 WarnGate = 1u << 1;

ChannelReadPortInstanceData& ReadStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<ChannelReadPortInstanceData*>(context.UserData());
}

const ChannelReadPortBound& ReadBoundOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const ChannelReadPortBound*>(context.UserData());
}

ChannelPortLookup ReadLookupOf(const ChannelReadPortSettings& settings) noexcept {
    ChannelPortLookup lookup;
    lookup.channel = settings.channel;
    lookup.location = settings.location;
    lookup.overrideLocation = settings.overrideLocation;
    // 처리기가 띄운 효과의 자료 고르기는 PU11b2·b3이 더한다(12.15.6절).
    lookup.ownerOnly = settings.autoLinkToSpawningChannel;
    lookup.tickingWorldsOnly = true;
    return lookup;
}

bool FindReadTarget(ChannelReadPortInstanceData& state,
                    const ChannelReadPortSettings& settings) noexcept {
    auto found = ChannelPortFind(*state.instance, ReadLookupOf(settings));
    if (!found) {
        state.hasTarget = false;
        state.target = PlumeChannelPortTarget();
        return false;
    }

    state.target = Move(found.Value());
    state.hasTarget = true;
    return true;
}

ErrorCode ReadNumRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadPortInstanceData& state = ReadStateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, static_cast<int32>(state.count));
    }

    return ErrorCode::None;
}

// Read(Index) → Success, 가변 출력 …이다(12.15.6절). 범위 밖이면 0과 거짓이다.
ErrorCode ReadRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadPortBound& bound = ReadBoundOf(context);
    const ChannelReadPortInstanceData& state = *bound.state;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 index = context.InputInt(0, row);
        const bool ok = index >= 0 && static_cast<usize>(index) < state.count;
        if (ok) {
            bound.pins.ReadRow(context, row, state.store, static_cast<usize>(index), state.origin);
        } else {
            bound.pins.ZeroRow(context, row);
        }

        const bool success = ok && bound.pins.AllValid();
        context.SetOutputInt(0, row, success ? vm::VmTrue : vm::VmFalse);
    }

    return ErrorCode::None;
}

// Consume(Consume) → Success, Index, 가변 출력 …이다(12.15.6절 — UE RC:1691–1767). 입력이 참인
// 행마다 행 차례로 번호를 하나 가져간다. 끝을 지나면 번호는 Num에 머문다.
ErrorCode ConsumeRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadPortBound& bound = ReadBoundOf(context);
    ChannelReadPortInstanceData& state = *bound.state;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const bool take = context.InputInt(0, row) != 0;
        int32 index = -1;
        if (take && state.consumed < state.count) {
            index = static_cast<int32>(state.consumed);
            ++state.consumed;
        }

        if (index >= 0) {
            bound.pins.ReadRow(context, row, state.store, static_cast<usize>(index), state.origin);
        } else {
            bound.pins.ZeroRow(context, row);
        }

        const bool success = index >= 0 && bound.pins.AllValid();
        context.SetOutputInt(0, row, success ? vm::VmTrue : vm::VmFalse);
        context.SetOutputInt(1, row, index);
    }

    return ErrorCode::None;
}

} // namespace

ChannelReadPortRuntime::ChannelReadPortRuntime(Allocator& allocator,
                                               const ChannelReadPortSettings& settings) noexcept
    : allocator_(&allocator), settings_(settings) {
}

Result<void>
ChannelReadPortRuntime::InitInstance(void* data,
                                     const PlumePortInstanceContext& context) const noexcept {
    ChannelReadPortInstanceData* state =
        ConstructAt<ChannelReadPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    state->runtime = this;
    // 결합이 가변 핀을 변수에 맞추도록 layout을 먼저 찾는다(못 찾으면 tick이 다시 찾는다).
    if (!settings_.channel.IsNull() && FindReadTarget(*state, settings_)) {
        state->layout = state->target.layout;
    }

    return Result<void>::Success();
}

void ChannelReadPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<ChannelReadPortInstanceData*>(data));
}

bool ChannelReadPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                          float deltaSeconds) const noexcept {
    (void)context;
    (void)deltaSeconds;
    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    state.store = nullptr;
    state.count = 0;
    state.consumed = 0;
    state.origin = ChannelPortOrigin(*state.instance);
    if (settings_.channel.IsNull()) {
        return false;
    }

    // 칸이 거짓이어도 낡음은 tick마다 본다(12.15.6절 — 쓰기 포트와 같은 규칙).
    if (!state.hasTarget || settings_.updateSourceDataEveryTick ||
        !ChannelPortAlive(*state.instance, state.target, true)) {
        if (!FindReadTarget(state, settings_)) {
            return false;
        }
    }

    if (state.target.layout.Get() != state.layout.Get()) {
        return true;
    }

    const bool previous = !settings_.readCurrentFrame;
    if (previous && !state.target.keepPrevious) {
        // 쿠킹 Warning(PUD589)이고, 쿠킹 뒤 자산이 바뀐 경우를 위해 실행 때도 한 번 알린다.
        if (TakeFirstWarning(WarnPrevious)) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel reader in system {System} reads the previous frame "
                         "of data channel {Channel}, which does not keep it; nothing is read",
                         state.instance->SystemName(), settings_.channel);
        }

        return false;
    }

    // 강제 채널의 지금 프레임 읽기가 gate 앞 phase에서 돌면 한 번 알린다(PUD598).
    if (state.target.enforce && settings_.readCurrentFrame) {
        const PlumeWorldSubsystem* plume = PlumePortWorldOf(*state.instance).plume;
        const int32 phase = plume != nullptr ? plume->ActivePhase() : -1;
        const uint32 first = ChannelReadFirstPhase(state.target.finalPhase);
        if (phase >= 0 && static_cast<uint32>(phase) < first && TakeFirstWarning(WarnGate)) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel reader in system {System} reads the current frame of "
                         "data channel {Channel} before its final write phase has run; some writes "
                         "will be missed",
                         state.instance->SystemName(), settings_.channel);
        }
    }

    PlumeChannelSubsystem* channels = ChannelPortSubsystem(*state.instance, true);
    if (channels == nullptr) {
        return false;
    }

    auto resolved = channels->ResolveData(state.target.handler, state.target.data);
    if (!resolved) {
        return false;
    }

    state.store = &resolved.Value()->Cpu(previous);
    state.count = state.store->Count();
    return false;
}

Result<PlumeVmBoundExternal> ChannelReadPortRuntime::Bind(const PlumePortBindInfo& info,
                                                          void* data) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr || info.functionVersion != names::FunctionVersion ||
        !info.specifiers.IsEmpty() || !info.variadicInputs.IsEmpty()) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    if (info.function == names::Num) {
        if (info.inputCount != 0 || info.outputCount != names::NumOutputs ||
            !info.variadicOutputs.IsEmpty()) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        return BindResult::Success(PlumeVmBoundExternal{&ReadNumRows, &state});
    }

    const bool read = info.function == names::Read;
    const bool consume = info.function == names::Consume;
    if (!read && !consume) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const uint32 fixedInputs = read ? names::ReadFixedInputs : names::ConsumeFixedInputs;
    const uint32 fixedOutputs = read ? names::ReadFixedOutputs : names::ConsumeFixedOutputs;
    if (info.inputCount != fixedInputs) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const PlumeVmExternalFunction function = read ? &ReadRows : &ConsumeRows;
    String key(*allocator_);
    if (auto made = ChannelPinKey(info.variadicOutputs, key); !made) {
        return BindResult::Failure(made.Error());
    }

    for (const UniquePtr<ChannelReadPortBound>& bound : state.bound) {
        if (bound->consume == consume && bound->pinKey.View() == key.View()) {
            return BindResult::Success(PlumeVmBoundExternal{function, bound.Get()});
        }
    }

    auto made = UniquePtr<ChannelReadPortBound>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return BindResult::Failure(made.Error());
    }

    ChannelReadPortBound& bound = *made.Value();
    bound.state = &state;
    bound.consume = consume;
    bound.pinKey = Move(key);
    String missing(*allocator_);
    auto slots = bound.pins.Build(state.layout.Get(), info.variadicOutputs, fixedOutputs, missing);
    if (!slots) {
        return BindResult::Failure(slots.Error() == ErrorCode::OutOfMemory ? slots.Error()
                                                                           : ErrorCode::NotFound);
    }

    if (fixedOutputs + slots.Value() != info.outputCount) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    if (state.layout && !bound.pins.AllValid()) {
        Log::Warning(LogEnginePlume,
                     "Plume data channel reader in system {System} accesses variables that do not "
                     "exist in data channel {Channel}: {Names}",
                     state.instance->SystemName(), settings_.channel, missing.View());
    }

    if (auto pushed = state.bound.TryPushBack(Move(made.Value())); !pushed) {
        return BindResult::Failure(pushed.Error());
    }

    return BindResult::Success(PlumeVmBoundExternal{function, &bound});
}

PlumePortTickGroups ChannelReadPortRuntime::TickGroups(const void* data) const noexcept {
    PlumePortTickGroups groups;
    const auto& state = *static_cast<const ChannelReadPortInstanceData*>(data);
    if (state.hasTarget && state.target.enforce) {
        groups.first = ChannelReadFirstPhase(state.target.finalPhase);
    }

    return groups;
}

bool ChannelReadPortRuntime::TakeFirstWarning(uint32 kind) const noexcept {
    return (warned_.FetchOr<platform::MemoryOrder::Relaxed>(kind) & kind) == 0;
}

} // namespace rocks
