#include "ChannelReadPortRuntime.h"

#include "ChannelPortNames.h"
#include "ChannelPortWorld.h"
#include "ChannelReadPortInstanceData.h"
#include "EnginePlumeLog.h"
#include "PlumeChannelSpawnMode.h"
#include "PlumeChannelSpawnScaleMode.h"
#include "PlumePortRandom.h"
#include "PlumePortVmShared.h"
#include "PlumePortWorld.h"

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeChannelData.h>
#include <Plume/PlumeCompiledSpecifierData.h>
#include <Plume/PlumeCompiledVariadicPin.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>

// ChannelReadPort 실행 객체와 VM 함수다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.6–12.15.8절 — UE NiagaraDataInterfaceDataChannelRead.cpp
// InitPerInstanceData·PerInstanceTick·Num·Read·Consume·GetNDCSpawnData·SpawnConditional·SpawnDirect·
// ScaleSpawnCount·PostStageTick).
namespace rocks {

namespace {

namespace names = channel_port;
namespace vm = plume_port_vm;

// 경고 종류 bit다(실행 객체마다 종류마다 한 번).
constexpr uint32 WarnPrevious = 1u << 0;
constexpr uint32 WarnGate = 1u << 1;
constexpr uint32 WarnSpawnVariable = 1u << 2;
constexpr uint32 WarnSpawnMemory = 1u << 3;

// 생성 함수 고정 입력 번호다(12.15.7절 — 서술 입력 차례).
constexpr uint32 SpawnEnableInput = 0;
constexpr uint32 SpawnEmitterInput = 1;
constexpr uint32 SpawnModeInput = 2;
constexpr uint32 SpawnOperatorInput = 3;
constexpr uint32 SpawnMinInput = 4;
constexpr uint32 SpawnMaxInput = 5;
constexpr uint32 SpawnScaleMinInput = 3;
constexpr uint32 SpawnScaleMaxInput = 4;
constexpr uint32 SpawnClampMinInput = 5;
constexpr uint32 SpawnClampMaxInput = 6;

// specifier 변수의 최대 성분 수다(vec4).
constexpr usize SpawnVariableComponents = 4;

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

const ChannelReadSpawnBound& SpawnBoundOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const ChannelReadSpawnBound*>(context.UserData());
}

// 행 row의 생성 호출이 셀 이미터 표다(UE bSpawn·bApply — 자료가 있고 원소가 있고 이번 step을 세고
// Enable이 참이고 Emitter ID가 이 시스템의 Active 이미터). 아니면 null이다.
ChannelEmitterSpawns* SpawnTableFor(ChannelReadPortInstanceData& state,
                                    const PlumeVmExternalContext& context, int32 row) noexcept {
    if (!state.spawnOpen || state.store == nullptr ||
        context.InputInt(SpawnEnableInput, row) == 0) {
        return nullptr;
    }

    const int32 emitter = context.InputInt(SpawnEmitterInput, row);
    if (emitter < 0 || static_cast<usize>(emitter) >= state.spawns.Size() ||
        static_cast<usize>(emitter) >= state.instance->EmitterCount() ||
        state.instance->Emitter(static_cast<usize>(emitter)).ExecutionState() !=
            PlumeExecutionState::Active) {
        return nullptr;
    }

    return &state.spawns[static_cast<usize>(emitter)];
}

// Override·Accumulate만 센다(None·모르는 값은 아무것도 하지 않음 — UE RC:1828).
bool SpawnCountMode(int32 mode) noexcept {
    return mode == static_cast<int32>(PlumeChannelSpawnMode::Override) ||
           mode == static_cast<int32>(PlumeChannelSpawnMode::Accumulate);
}

void ApplySpawnCount(ChannelSpawnCount& entry, int32 mode, uint32 count) noexcept {
    if (mode == static_cast<int32>(PlumeChannelSpawnMode::Override)) {
        entry.count = count;
        return;
    }

    const uint32 room = NumericLimits<uint32>::Max() - entry.count;
    entry.count += count < room ? count : room;
}

// UE FMath::Clamp(X, Min, Max) = X < Min ? Min : (X < Max ? X : Max)다(NaN은 Max).
template <typename T>
T SpawnClamp(T value, T min, T max) noexcept {
    return value < min ? min : (value < max ? value : max);
}

// min + rand × (max − min)이다(UE RandRange(float) — 원소 번호를 난수 stream으로).
float SpawnRandScale(const PlumeVmExternalContext& context, int32 row, usize element, float min,
                     float max) noexcept {
    return min + context.Random01(row, static_cast<uint32>(element)) * (max - min);
}

// GetNDCSpawnData(Emitter ID, Spawned Particle Exec Index) → NDC Index, NDC Spawn Index, NDC Spawn
// Count다(12.15.7절). 이 포트가 낸 항목의 생성 실행 안에서만 답하고 그 밖은 −1 셋이다.
ErrorCode SpawnDataRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadPortInstanceData& state = ReadStateOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const int32 emitter = context.InputInt(0, row);
        const int32 exec = context.InputInt(1, row);
        ChannelSpawnLookup lookup;
        if (state.runEmitter >= 0 && emitter == state.runEmitter) {
            if (state.runElement >= 0) {
                if (exec >= 0 && exec < state.runCount) {
                    lookup.element = state.runElement;
                    lookup.spawnIndex = exec;
                    lookup.spawnCount = state.runCount;
                }
            } else if (static_cast<usize>(emitter) < state.spawns.Size()) {
                lookup = state.spawns[static_cast<usize>(emitter)].Find(exec);
            }
        }

        context.SetOutputInt(0, row, lookup.element);
        context.SetOutputInt(1, row, lookup.spawnIndex);
        context.SetOutputInt(2, row, lookup.spawnCount);
    }

    return ErrorCode::None;
}

// SpawnConditional(Enable, Emitter ID, Mode, Operator, Min, Max, 조건 …)이다(UE RC:1783–1903).
ErrorCode SpawnConditionalRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadSpawnBound& bound = SpawnBoundOf(context);
    ChannelReadPortInstanceData& state = *bound.state;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        ChannelEmitterSpawns* table = SpawnTableFor(state, context, row);
        const int32 mode = context.InputInt(SpawnModeInput, row);
        if (table == nullptr || !SpawnCountMode(mode)) {
            continue;
        }

        const int32 op = context.InputInt(SpawnOperatorInput, row);
        const int32 spawnMin = math::Max(0, context.InputInt(SpawnMinInput, row));
        const int32 spawnMax = math::Max(0, context.InputInt(SpawnMaxInput, row));
        Span<ChannelSpawnCount> counts = table->Counts();
        for (usize element = 0; element < counts.Size(); ++element) {
            if (!bound.pins.MatchRow(context, row, *state.store, element, state.origin, op)) {
                continue;
            }

            const float rand = context.Random01(row, static_cast<uint32>(element));
            const int32 count = PlumePortRandRange(rand, spawnMin, spawnMax);
            ApplySpawnCount(counts[element], mode, static_cast<uint32>(math::Max(0, count)));
        }
    }

    return ErrorCode::None;
}

// specifier 변수 크기다(UE NDCValueSize — int·float는 |값|, 벡터·position은 길이).
double SpawnVariableSize(const ChannelReadSpawnBound& bound, const ChannelReadPortInstanceData& state,
                         usize element) noexcept {
    double values[SpawnVariableComponents] = {};
    const usize read = bound.pins.ReadComponents(*state.store, element, state.origin,
                                                 Span<double>(values, SpawnVariableComponents));
    if (!bound.vector) {
        return read > 0 ? math::Abs(values[0]) : 0.0;
    }

    double squared = 0.0;
    for (usize index = 0; index < read; ++index) {
        // UE는 float 벡터 Size다.
        const float component = static_cast<float>(values[index]);
        squared += static_cast<double>(component) * static_cast<double>(component);
    }

    return static_cast<double>(math::Sqrt(static_cast<float>(squared)));
}

// SpawnDirect(Enable, Emitter ID, Mode, RandomScaleMin·Max, ClampMin·Max)다(UE RC:1924–2000).
ErrorCode SpawnDirectRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadSpawnBound& bound = SpawnBoundOf(context);
    ChannelReadPortInstanceData& state = *bound.state;
    if (!bound.valid) {
        return ErrorCode::None;
    }

    for (int32 row = 0; row < context.RowCount(); ++row) {
        ChannelEmitterSpawns* table = SpawnTableFor(state, context, row);
        const int32 mode = context.InputInt(SpawnModeInput, row);
        if (table == nullptr || !SpawnCountMode(mode)) {
            continue;
        }

        const float scaleMin = context.InputFloat(SpawnScaleMinInput, row);
        const float scaleMax = context.InputFloat(SpawnScaleMaxInput, row);
        const int32 clampMin = math::Max(0, context.InputInt(SpawnClampMinInput, row));
        const int32 clampInput = context.InputInt(SpawnClampMaxInput, row);
        const int32 clampMax = clampInput < 0 ? NumericLimits<int32>::Max() : clampInput;
        Span<ChannelSpawnCount> counts = table->Counts();
        for (usize element = 0; element < counts.Size(); ++element) {
            const double size = SpawnVariableSize(bound, state, element);
            const float scale = SpawnRandScale(context, row, element, scaleMin, scaleMax);
            // UE TruncToInt32 — int32 범위 밖·NaN은 정의되지 않아 범위 끝·0으로 둔다.
            const double scaled = size * static_cast<double>(scale);
            int32 count = 0;
            if (scaled >= static_cast<double>(NumericLimits<int32>::Max())) {
                count = NumericLimits<int32>::Max();
            } else if (scaled <= static_cast<double>(NumericLimits<int32>::Min())) {
                count = NumericLimits<int32>::Min();
            } else if (scaled == scaled) {
                count = static_cast<int32>(scaled);
            }

            const int32 clamped = SpawnClamp(count, clampMin, clampMax);
            ApplySpawnCount(counts[element], mode, static_cast<uint32>(math::Max(0, clamped)));
        }
    }

    return ErrorCode::None;
}

// ScaleSpawnCount(Enable, Emitter ID, Mode, RandomScaleMin·Max, ClampMin·Max)다(UE RC:2002–2080).
ErrorCode ScaleSpawnCountRows(const PlumeVmExternalContext& context) noexcept {
    const ChannelReadSpawnBound& bound = SpawnBoundOf(context);
    ChannelReadPortInstanceData& state = *bound.state;
    if (!bound.valid) {
        return ErrorCode::None;
    }

    for (int32 row = 0; row < context.RowCount(); ++row) {
        ChannelEmitterSpawns* table = SpawnTableFor(state, context, row);
        if (table == nullptr) {
            continue;
        }

        const bool overrideScale = context.InputInt(SpawnModeInput, row) ==
                                   static_cast<int32>(PlumeChannelSpawnScaleMode::Override);
        const float scaleMin = context.InputFloat(SpawnScaleMinInput, row);
        const float scaleMax = context.InputFloat(SpawnScaleMaxInput, row);
        const float clampMin = math::Max(0.0f, context.InputFloat(SpawnClampMinInput, row));
        const float clampInput = context.InputFloat(SpawnClampMaxInput, row);
        const float clampMax = clampInput < 0.0f ? NumericLimits<float>::Max() : clampInput;
        Span<ChannelSpawnCount> counts = table->Counts();
        for (usize element = 0; element < counts.Size(); ++element) {
            const float size = static_cast<float>(SpawnVariableSize(bound, state, element));
            const float scale = SpawnRandScale(context, row, element, scaleMin, scaleMax);
            const float clamped = SpawnClamp(size * scale, clampMin, clampMax);
            if (overrideScale) {
                counts[element].scale = clamped;
            } else {
                counts[element].scale *= clamped;
            }
        }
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
    (void)deltaSeconds;
    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    state.store = nullptr;
    state.count = 0;
    state.consumed = 0;
    state.spawnOpen = false;
    state.runEmitter = -1;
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
    // 생성 함수는 원소가 있을 때, warmup이 아닐 때, 고정 틱이면 칸에 따라 마지막 번에만 센다
    // (12.15.7절 — UE bProcessCurrentTick, PUD597·PUD599).
    const bool lastStep = context.stepNumber + 1 >= context.stepCount;
    if (state.spawnBound && state.count > 0 && !context.warmingUp &&
        (!settings_.onlySpawnOnceOnSubticks || lastStep)) {
        OpenSpawns(state);
    }

    return false;
}

void ChannelReadPortRuntime::OpenSpawns(ChannelReadPortInstanceData& state) const noexcept {
    const usize emitters = state.instance->EmitterCount();
    while (state.spawns.Size() < emitters) {
        if (auto made = state.spawns.TryEmplaceBack(*allocator_); !made) {
            break;
        }
    }

    bool ready = state.spawns.Size() >= emitters;
    for (usize emitter = 0; ready && emitter < emitters; ++emitter) {
        ready = static_cast<bool>(state.spawns[emitter].Reset(state.count));
    }

    if (!ready) {
        if (TakeFirstWarning(WarnSpawnMemory)) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel reader in system {System} could not allocate its "
                         "spawn counts for data channel {Channel}; spawning from it is skipped",
                         state.instance->SystemName(), settings_.channel);
        }

        return;
    }

    state.spawnOpen = true;
}

Result<void> ChannelReadPortRuntime::AppendSpawns(void* data,
                                                  const PlumePortInstanceContext& context,
                                                  int32 emitter,
                                                  Array<PlumePortSpawnEntry>& out) const noexcept {
    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    if (!state.spawnOpen || emitter < 0 || static_cast<usize>(emitter) >= state.spawns.Size()) {
        return Result<void>::Success();
    }

    return state.spawns[static_cast<usize>(emitter)].Finish(
        settings_.overrideSpawnGroupToChannelIndex, context.source, out);
}

void ChannelReadPortRuntime::BeginSpawnRun(void* data, int32 emitter,
                                           const PlumePortSpawnEntry* entry) const noexcept {
    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    if (entry == nullptr) {
        state.runEmitter = -1;
        state.runElement = -1;
        state.runCount = 0;
        return;
    }

    state.runEmitter = emitter;
    state.runElement = entry->element;
    state.runCount = entry->count;
    if (entry->element < 0 && emitter >= 0 && static_cast<usize>(emitter) < state.spawns.Size()) {
        state.spawns[static_cast<usize>(emitter)].BuildTable(
            static_cast<uint32>(math::Max(0, entry->count)));
    }
}

Result<PlumeVmBoundExternal> ChannelReadPortRuntime::Bind(const PlumePortBindInfo& info,
                                                          void* data) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    auto& state = *static_cast<ChannelReadPortInstanceData*>(data);
    if (info.function == names::GetNDCSpawnData || info.function == names::SpawnConditional ||
        info.function == names::SpawnDirect || info.function == names::ScaleSpawnCount) {
        return BindSpawn(info, state);
    }

    if (info.functionVersion != names::FunctionVersion || !info.specifiers.IsEmpty() ||
        !info.variadicInputs.IsEmpty()) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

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

Result<PlumeVmBoundExternal>
ChannelReadPortRuntime::BindSpawn(const PlumePortBindInfo& info,
                                  ChannelReadPortInstanceData& state) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    const bool conditional = info.function == names::SpawnConditional;
    const bool direct = info.function == names::SpawnDirect;
    const bool scale = info.function == names::ScaleSpawnCount;
    const uint32 version = conditional ? names::SpawnConditionalVersion : names::FunctionVersion;
    if (info.functionVersion != version || !info.variadicOutputs.IsEmpty() ||
        (!conditional && !info.variadicInputs.IsEmpty())) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    if (info.function == names::GetNDCSpawnData) {
        if (!info.specifiers.IsEmpty() || info.inputCount != names::SpawnDataInputs ||
            info.outputCount != names::SpawnDataOutputs) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        return BindResult::Success(PlumeVmBoundExternal{&SpawnDataRows, &state});
    }

    if (info.outputCount != 0) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    // SpawnDirect·ScaleSpawnCount는 specifier 변수(VarName·VarType)를 가변 핀 하나로 맞춘다.
    Array<PlumeCompiledVariadicPin> variable(*allocator_);
    Span<const PlumeCompiledVariadicPin> pins = info.variadicInputs;
    bool vector = false;
    bool accepted = true;
    if (direct || scale) {
        if (info.inputCount != names::SpawnScaleInputs) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        StringView name;
        StringView type;
        for (const PlumeCompiledSpecifierData& specifier : info.specifiers) {
            if (specifier.key.View() == names::VarNameKey) {
                name = specifier.value.View();
            } else if (specifier.key.View() == names::VarTypeKey) {
                type = specifier.value.View();
            } else {
                return BindResult::Failure(ErrorCode::NotFound);
            }
        }

        // UE가 받는 타입이다(SpawnDirect는 int만, ScaleSpawnCount는 int·float·벡터·position —
        // RC:1292–1350).
        vector = type == "vec2" || type == "vec3" || type == "vec4" || type == "position";
        accepted = type == "int" || (scale && (type == "float" || vector));
        auto made = variable.TryEmplaceBack(*allocator_);
        if (!made) {
            return BindResult::Failure(made.Error());
        }

        if (auto copied = made.Value()->name.TryAppend(name); !copied) {
            return BindResult::Failure(copied.Error());
        }

        if (auto copied = made.Value()->type.TryAppend(accepted ? type : StringView("int"));
            !copied) {
            return BindResult::Failure(copied.Error());
        }

        pins = variable.View();
    } else if (!info.specifiers.IsEmpty()) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    const uint32 fixedInputs =
        conditional ? names::SpawnConditionalFixedInputs : names::SpawnScaleInputs;
    // 결합 열쇠는 가변 핀 열쇠 뒤에 함수 이름이다(같은 함수·같은 핀이면 다시 쓴다).
    String key(*allocator_);
    if (auto made = ChannelPinKey(pins, key); !made) {
        return BindResult::Failure(made.Error());
    }

    if (auto appended = key.TryAppend("|"); !appended) {
        return BindResult::Failure(appended.Error());
    }

    if (auto appended = key.TryAppend(info.function); !appended) {
        return BindResult::Failure(appended.Error());
    }

    const PlumeVmExternalFunction function = conditional ? &SpawnConditionalRows
                                             : direct    ? &SpawnDirectRows
                                                         : &ScaleSpawnCountRows;
    state.spawnBound = true;
    for (const UniquePtr<ChannelReadSpawnBound>& bound : state.spawnBinds) {
        if (bound->pinKey.View() == key.View()) {
            return BindResult::Success(PlumeVmBoundExternal{function, bound.Get()});
        }
    }

    auto made = UniquePtr<ChannelReadSpawnBound>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return BindResult::Failure(made.Error());
    }

    ChannelReadSpawnBound& bound = *made.Value();
    bound.state = &state;
    bound.vector = vector;
    bound.pinKey = Move(key);
    String missing(*allocator_);
    // specifier 변수는 VM 입력이 아니라 성분 번호를 쓰지 않는다.
    const uint32 firstSlot = conditional ? fixedInputs : 0;
    auto slots = bound.pins.Build(state.layout.Get(), pins, firstSlot, missing);
    if (!slots) {
        if (slots.Error() == ErrorCode::OutOfMemory || conditional) {
            return BindResult::Failure(slots.Error() == ErrorCode::OutOfMemory
                                           ? slots.Error()
                                           : ErrorCode::NotFound);
        }

        accepted = false; // VarType이 등록 타입이 아니다
    }

    if (conditional) {
        if (fixedInputs + slots.Value() != info.inputCount) {
            return BindResult::Failure(ErrorCode::NotFound);
        }

        if (state.layout && !bound.pins.AllValid()) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel reader in system {System} spawns on conditions for "
                         "variables that do not exist in data channel {Channel}: {Names}",
                         state.instance->SystemName(), settings_.channel, missing.View());
        }
    } else {
        // 변수가 없거나 받지 않는 타입이면 아무것도 하지 않는다(PUD591 — Warning 한 번).
        bound.valid = accepted && state.layout && bound.pins.AllValid();
        if (state.layout && !bound.valid && TakeFirstWarning(WarnSpawnVariable)) {
            Log::Warning(LogEnginePlume,
                         "Plume data channel reader in system {System} calls {Function} with "
                         "variable {Variable} that is not a supported variable of data channel "
                         "{Channel}; the call does nothing",
                         state.instance->SystemName(), info.function, pins[0].name.View(),
                         settings_.channel);
        }
    }

    if (auto pushed = state.spawnBinds.TryPushBack(Move(made.Value())); !pushed) {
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
