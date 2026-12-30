#include "CollisionQueryPortRuntime.h"

#include "CollisionQueryPortInstanceData.h"
#include "CollisionQueryPortNames.h"
#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"
#include "PlumePortVmShared.h"
#include "PlumePortWorld.h"

#include <Base/NumericLimits.h>
#include <Base/PlacementNew.h>
#include <Collision/CollisionTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Clock.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumePortBindInfo.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/World.h>

// CollisionQueryPort 실행 객체와 VM
// 함수다(Docs/Design/Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md 9.22.5·9.22.6절 — UE
// NiagaraDataInterfaceCollisionQuery.cpp PerformQuerySyncCPU·
// PerformQueryAsyncCPU·PerInstanceTick·PerInstanceTickPostSimulate, NiagaraCollision.cpp
// SubmitQuery·PerformQuery·DispatchQueries·CollectResults·GetQueryResult).
namespace rocks {

namespace {

namespace collision_names = collision_query_port;
namespace vm = plume_port_vm;

// 경고 종류 bit다(9.22.6절 알림 규칙 — 실행 객체마다 종류마다 한 번).
constexpr uint32 WarnNonFiniteBit = 1u << 0;
constexpr uint32 WarnChannel = 1u << 1;
constexpr uint32 WarnTraceFailed = 1u << 2;
constexpr uint32 WarnResultsDropped = 1u << 3;

// 비동기 질의를 쌓지 않는 길이²다(UE SubmitQuery의 SMALL_NUMBER).
constexpr double MinQueuedLengthSquared = 1.0e-8;

// 입력 다섯(TraceStartWorld·TraceEndWorld·TraceChannel·SkipTrace·TraceComplex)의 첫 성분부터 각
// 성분 자리다.
constexpr uint32 StartInput = 0;
constexpr uint32 EndInput = 3;
constexpr uint32 ChannelInput = 6;
constexpr uint32 SkipInput = 7;
constexpr uint32 ComplexInput = 8;

// 결과 출력 일곱의 첫 성분부터 각 성분 자리다.
constexpr uint32 ValidOutput = 0;
constexpr uint32 InsideOutput = 1;
constexpr uint32 HitPositionOutput = 2;
constexpr uint32 NormalOutput = 5;
constexpr uint32 FrictionOutput = 8;
constexpr uint32 RestitutionOutput = 9;
constexpr uint32 SurfaceOutput = 10;

CollisionQueryPortInstanceData& CollisionStateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<CollisionQueryPortInstanceData*>(context.UserData());
}

// 시뮬레이션 좌표의 원점(World 좌표)이다(그 인스턴스의 지금 LWC tile — UE
// ConvertSimulationPositionToWorld의 거꾸로).
Vec3d TileOrigin(const PlumeSystemInstance& instance) noexcept {
    return Vec3d(instance.LwcTile()) * static_cast<double>(PlumeLwcTileSize);
}

bool CpuQueriesEnabled() noexcept {
    return engine_plume_variables::CollisionCpuEnabledVar.GetOrDefault() != 0;
}

void WarnNonFiniteTrace(const CollisionQueryPortInstanceData& state) noexcept {
    if (state.runtime->TakeFirstWarning(WarnNonFiniteBit)) {
        Log::Warning(LogEnginePlume,
                     "Plume CollisionQuery in system {System} got a non-finite trace position; the "
                     "trace is skipped",
                     state.instance->SystemName());
    }
}

void WarnBadChannel(const CollisionQueryPortInstanceData& state, int32 channel) noexcept {
    if (state.runtime->TakeFirstWarning(WarnChannel)) {
        Log::Warning(LogEnginePlume,
                     "Plume CollisionQuery in system {System} got trace channel {Channel} outside "
                     "the collision channels; the trace is skipped",
                     state.instance->SystemName(), channel);
    }
}

// 행 하나의 입력 다섯을 질의로 읽는다(first는 TraceStartWorld 성분 자리). 비유한 위치·범위 밖
// 채널이면 경고하고 거짓이다(9.22.6절 입력 검사 — PUD401). 위치는 World 좌표로 바꾼다.
bool ReadTrace(const CollisionQueryPortInstanceData& state, const PlumeVmExternalContext& context,
               int32 row, uint32 first, CollisionQueryPortTrace& trace) noexcept {
    const Vec3 start = vm::InputVec3(context, first + StartInput, row);
    const Vec3 end = vm::InputVec3(context, first + EndInput, row);
    const int32 channel = context.InputInt(first + ChannelInput, row);
    if (!start.IsFinite() || !end.IsFinite()) {
        WarnNonFiniteTrace(state);
        return false;
    }

    if (channel < 0 || channel >= static_cast<int32>(CollisionChannelCount)) {
        WarnBadChannel(state, channel);
        return false;
    }

    const Vec3d origin = TileOrigin(*state.instance);
    trace.start = origin + Vec3d(start);
    trace.end = origin + Vec3d(end);
    trace.channel = static_cast<CollisionChannel>(channel);
    trace.traceComplex = context.InputInt(first + ComplexInput, row) != 0;
    return true;
}

// 질의 하나다(UE PerformQuery·DispatchQueries의 질의 인자 — 9.22.6절 공통). World가 없으면 hit
// 없음이다. 질의 실패는 경고하고 hit 없음이다(PUD404).
CollisionQueryPortResult Trace(const CollisionQueryPortInstanceData& state, const World* world,
                               const CollisionQueryPortTrace& trace) noexcept {
    CollisionQueryPortResult result;
    if (world == nullptr) {
        return result;
    }

    QueryParams params;
    params.traceTag = collision_names::TraceTag;
    params.ownerTag = collision_names::OwnerTag;
    params.traceComplex = trace.traceComplex;
    params.findInitialOverlaps = false;
    params.returnFaceIndex = false;
    params.returnPhysicalMaterial = true;
    params.ignoreTouches = true;
    HitResult hit;
    auto traced = TryLineTraceFirst(*world, trace.start, trace.end,
                                    QueryFilter::ByChannel(trace.channel), params, hit);
    if (!traced) {
        if (state.runtime->TakeFirstWarning(WarnTraceFailed)) {
            Log::Warning(
                LogEnginePlume,
                "Plume CollisionQuery in system {System} trace failed ({Error}); the trace "
                "reports no hit",
                state.instance->SystemName(), ErrorCodeName(traced.Error()));
        }

        return result;
    }

    if (!traced.Value()) {
        return result;
    }

    result.hit = true;
    result.insideMesh = hit.startPenetrating;
    result.position = hit.impactPoint;
    result.normal = Vec3(hit.impactNormal);
    result.friction = static_cast<float>(hit.friction);
    result.restitution = static_cast<float>(hit.restitution);
    result.surfaceIndex = static_cast<int32>(hit.surfaceType);
    return result;
}

// 결과 출력 일곱을 쓴다(first는 CollisionValid 자리). hit가 아니면 모두 0·거짓이다. 위치는 지금
// tile 상대로 되돌린다.
void WriteResult(const PlumeVmExternalContext& context, int32 row, uint32 first,
                 const CollisionQueryPortResult& result, const Vec3d& origin) noexcept {
    const bool hit = result.hit;
    vm::SetBool(context, first + ValidOutput, row, hit);
    vm::SetBool(context, first + InsideOutput, row, hit && result.insideMesh);
    vm::SetVec3(context, first + HitPositionOutput, row,
                hit ? Vec3(result.position - origin) : Vec3::Zero());
    vm::SetVec3(context, first + NormalOutput, row, hit ? result.normal : Vec3::Zero());
    context.SetOutputFloat(first + FrictionOutput, row, hit ? result.friction : 0.0f);
    context.SetOutputFloat(first + RestitutionOutput, row, hit ? result.restitution : 0.0f);
    context.SetOutputInt(first + SurfaceOutput, row, hit ? result.surfaceIndex : 0);
}

// 동기 함수다(9.22.6절 — 행마다 SkipTrace → CVar → 입력 검사 → 질의 → 출력).
ErrorCode SyncRows(const PlumeVmExternalContext& context) noexcept {
    CollisionQueryPortInstanceData& state = CollisionStateOf(context);
    // World 질의는 게임 스레드 전용이다(PUD398 — 조용히 건너뛰지 않는다).
    if (!state.runtime->OnOwnerThread()) {
        return ErrorCode::WrongContext;
    }

    const World* world = PlumePortWorldOf(*state.instance).world;
    const Vec3d origin = TileOrigin(*state.instance);
    const bool enabled = CpuQueriesEnabled();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        CollisionQueryPortResult result;
        CollisionQueryPortTrace trace;
        if (context.InputInt(SkipInput, row) == 0 && enabled &&
            ReadTrace(state, context, row, 0, trace)) {
            result = Trace(state, world, trace);
        }

        WriteResult(context, row, 0, result, origin);
    }

    return ErrorCode::None;
}

// 비동기 함수다(9.22.6절 — 행마다 쌓기 뒤 지난 결과 읽기, UE 차례). 쌓기 할당 실패는 그 실행을
// OutOfMemory로 끝낸다(PUD404).
ErrorCode AsyncRows(const PlumeVmExternalContext& context) noexcept {
    CollisionQueryPortInstanceData& state = CollisionStateOf(context);
    const Vec3d origin = TileOrigin(*state.instance);
    const bool enabled = CpuQueriesEnabled();
    constexpr uint32 TraceFirst = 1;
    constexpr uint32 ResultFirst = 1;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        int32 next = 0;
        CollisionQueryPortTrace trace;
        if (context.InputInt(TraceFirst + SkipInput, row) == 0 && enabled &&
            ReadTrace(state, context, row, TraceFirst, trace) &&
            (trace.end - trace.start).LengthSquared() > MinQueuedLengthSquared) {
            // 번호는 int32다(다 찬 목록은 더 쌓지 못한다 — 할당 실패와 같은 길).
            if (state.queued.Size() >= static_cast<usize>(NumericLimits<int32>::Max())) {
                return ErrorCode::OutOfMemory;
            }

            if (auto pushed = state.queued.TryPushBack(trace); !pushed) {
                return pushed.Error();
            }

            next = static_cast<int32>(state.queued.Size());
        }

        context.SetOutputInt(0, row, next);
        const int32 previous = context.InputInt(0, row);
        CollisionQueryPortResult result;
        if (previous >= 1 && static_cast<usize>(previous - 1) < state.results.Size()) {
            result = state.results[static_cast<usize>(previous - 1)];
        }

        WriteResult(context, row, ResultFirst, result, origin);
    }

    return ErrorCode::None;
}

// 지난 step이 쌓은 질의를 돌린다(9.22.5절 "돌리기"). 결과 맞추기 실패면 결과를 비우고 경고한다
// (모든 번호 무효 — PUD404).
void RunPending(CollisionQueryPortInstanceData& state) noexcept {
    if (auto resized = state.results.TryResize(state.pending.Size()); !resized) {
        const usize count = state.pending.Size();
        state.results.Clear();
        if (state.runtime->TakeFirstWarning(WarnResultsDropped)) {
            Log::Warning(LogEnginePlume,
                         "Plume CollisionQuery in system {System} could not store {Count} trace "
                         "results ({Error}); the results are dropped",
                         state.instance->SystemName(), count, ErrorCodeName(resized.Error()));
        }
    } else {
        const World* world = PlumePortWorldOf(*state.instance).world;
        for (usize index = 0; index < state.pending.Size(); ++index) {
            state.results[index] = Trace(state, world, state.pending[index]);
        }
    }

    state.pending.Clear();
    state.hasPending = false;
}

} // namespace

CollisionQueryPortRuntime::CollisionQueryPortRuntime(Allocator& allocator) noexcept
    : allocator_(&allocator), ownerThread_(platform::CurrentThreadId()) {
}

Result<void>
CollisionQueryPortRuntime::InitInstance(void* data,
                                        const PlumePortInstanceContext& context) const noexcept {
    CollisionQueryPortInstanceData* state =
        ConstructAt<CollisionQueryPortInstanceData>(data, *allocator_);
    state->instance = context.instance;
    state->runtime = this;
    return Result<void>::Success();
}

void CollisionQueryPortRuntime::DestroyInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    DestroyAt(static_cast<CollisionQueryPortInstanceData*>(data));
}

bool CollisionQueryPortRuntime::TickInstance(void* data, const PlumePortInstanceContext& context,
                                             float deltaSeconds) const noexcept {
    (void)context;
    (void)deltaSeconds;
    auto& state = *static_cast<CollisionQueryPortInstanceData*>(data);
    if (state.hasPending) {
        RunPending(state);
    }

    return false;
}

bool CollisionQueryPortRuntime::TickInstancePostSimulate(void* data,
                                                         const PlumePortInstanceContext& context,
                                                         float deltaSeconds) const noexcept {
    (void)context;
    (void)deltaSeconds;
    auto& state = *static_cast<CollisionQueryPortInstanceData*>(data);
    // 앞 tick이 늘 먼저 돌리지만, 남았으면 버리지 않고 먼저 돌린다.
    if (state.hasPending) {
        RunPending(state);
    }

    // 쌓인 목록과 빈 목록을 바꿔 쥔다(용량을 다시 쓴다).
    Array<CollisionQueryPortTrace> drained = Move(state.pending);
    state.pending = Move(state.queued);
    state.queued = Move(drained);
    state.queued.Clear();
    state.hasPending = true;
    return false;
}

void CollisionQueryPortRuntime::FrameEndInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    (void)context;
    auto& state = *static_cast<CollisionQueryPortInstanceData*>(data);
    if (state.hasPending) {
        RunPending(state);
    }
}

Result<PlumeVmBoundExternal> CollisionQueryPortRuntime::Bind(const PlumePortBindInfo& info,
                                                             void* data) const noexcept {
    using BindResult = Result<PlumeVmBoundExternal>;
    if (data == nullptr || info.functionVersion != collision_names::FunctionVersion ||
        !info.specifiers.IsEmpty()) {
        return BindResult::Failure(ErrorCode::NotFound);
    }

    if (info.function == collision_names::SyncTrace &&
        info.inputCount == collision_names::SyncInputs &&
        info.outputCount == collision_names::SyncOutputs) {
        return BindResult::Success(PlumeVmBoundExternal{&SyncRows, data});
    }

    if (info.function == collision_names::AsyncTrace &&
        info.inputCount == collision_names::AsyncInputs &&
        info.outputCount == collision_names::AsyncOutputs) {
        return BindResult::Success(PlumeVmBoundExternal{&AsyncRows, data});
    }

    return BindResult::Failure(ErrorCode::NotFound);
}

bool CollisionQueryPortRuntime::OnOwnerThread() const noexcept {
    return platform::CurrentThreadId() == ownerThread_;
}

bool CollisionQueryPortRuntime::TakeFirstWarning(uint32 kind) const noexcept {
    return (warned_.FetchOr<platform::MemoryOrder::Relaxed>(kind) & kind) == 0;
}

} // namespace rocks
