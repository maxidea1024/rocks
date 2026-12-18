#include "../../AiLog.h"
#include "BtRuntimeScriptTask.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Object/FunctionCall.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeRegistry.h>
#include <World/World.h>
#include <World/ScriptObjectPrepare.h>

// Sparks 스크립트 task 노드다(UE BTTask_BlueprintBase —
// Docs/Design/AiRuntime 14.4절–14.6절·14.12절): 에셋 노드의 template 만들기, 노드 객체 수명(BT
// instance마다 World에), 호출 규칙(호출마다 재정의 판정·빈 본문·AI 버전), task 실행.
namespace rocks {

namespace {

constexpr usize ScriptTaskFunctionCount = static_cast<usize>(BtScriptTaskFunction::Count);

// 재정의 가능 함수 이름이다(BtScriptTaskFunction 순서 — 함수 찾기·로그).
constexpr StringView ScriptTaskFunctionNames[ScriptTaskFunctionCount] = {
    "ReceiveExecute", "ReceiveExecuteAi", "ReceiveAbort",
    "ReceiveAbortAi", "ReceiveTick",      "ReceiveTickAi"};

// 로그의 기반 클래스 이름이다.
constexpr StringView ScriptTaskBaseName = "BtScriptTask";

using CreatedScriptNode = Result<UniquePtr<BtRuntimeNode>>;

// 실행 노드 함수 한 쌍(AI 버전·일반 버전) 가운데 부를 것이다(14.5절).
enum class ScriptCallPick : uint8 {
    // 둘 다 구현 없음.
    None,
    Ai,
    Generic,
    // AI 버전만 구현했고 주인이 AiController가 아니다(아무것도 부르지 않는다 — AID92).
    AiOnly
};

// 노드 객체를 빌려 function(task)을 부른다(호출 동안 Borrow를 쥔다 — World::With). handle이
// null이거나 World가 없으면 NotFound, 빌리지 못하면 그 오류다.
template <class Function>
auto WithScriptTask(BehaviorTreeComponent& owner, ObjectHandle handle,
                    Function&& function) noexcept {
    using Output = decltype(owner.GetWorld().With<BtScriptTask>(handle, function));
    if (handle.IsNull() || !owner.HasWorld()) {
        return Output::Failure(ErrorCode::NotFound);
    }

    return owner.GetWorld().With<BtScriptTask>(handle, Forward<Function>(function));
}

// 재정의가 있는지다(14.5절 — 호출마다 묻는다, AID85). NotReady는 객체마다 한 번 Warning 뒤
// 없음이다.
bool ScriptOverrides(BtScriptTask& task, const Guid& functionId,
                     BtScriptTaskFunction function) noexcept {
    const ScriptOverrideCheck check = QueryScriptOverride(task, functionId);
    if (check == ScriptOverrideCheck::Overridden) {
        return true;
    }

    BtScriptCallState& call = task.CallState();
    if (check == ScriptOverrideCheck::NotReady &&
        (call.warned & BtScriptCallState::WarnedNotReady) == 0) {
        call.warned |= BtScriptCallState::WarnedNotReady;
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script node {Node} override check for {Function} is not "
                     "ready; it is treated as not implemented",
                     call.node != nullptr ? call.node->NodeName() : StringView(),
                     ScriptTaskFunctionNames[static_cast<usize>(function)]);
    }

    return false;
}

// 함수 쌍에서 부를 것을 고른다(UE 순서: 주인이 AiController이고 AI 버전이 있으면 AI 버전). AI
// 버전만 있는데 주인이 AiController가 아니면 객체마다 한 번 Warning이다(AID92).
ScriptCallPick PickScriptCall(BtScriptTask& task, const Guid* functionIds,
                              BtScriptTaskFunction aiFunction,
                              BtScriptTaskFunction genericFunction) noexcept {
    const bool ai = ScriptOverrides(task, functionIds[static_cast<usize>(aiFunction)], aiFunction);
    const bool generic =
        ScriptOverrides(task, functionIds[static_cast<usize>(genericFunction)], genericFunction);
    BtScriptCallState& call = task.CallState();
    if (ai && !call.ownerController.IsNull()) {
        return ScriptCallPick::Ai;
    }

    if (generic) {
        return ScriptCallPick::Generic;
    }

    if (!ai) {
        return ScriptCallPick::None;
    }

    if ((call.warned & BtScriptCallState::WarnedAiOnly) == 0) {
        call.warned |= BtScriptCallState::WarnedAiOnly;
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script node {Node} implements only the AI version of "
                     "{Function} but its owner is not an AI controller",
                     call.node != nullptr ? call.node->NodeName() : StringView(),
                     ScriptTaskFunctionNames[static_cast<usize>(genericFunction)]);
    }

    return ScriptCallPick::AiOnly;
}

// 호출 상태 controller의 pawn이다(AID94 — UE AIOwner->GetPawn()).
WeakObjectRef<Pawn> ScriptTaskPawn(const BtScriptCallState& call) noexcept {
    if (call.world == nullptr || call.ownerController.IsNull()) {
        return WeakObjectRef<Pawn>();
    }

    auto pawn =
        call.world->With<AiController>(call.ownerController, [](AiController& controller) noexcept {
            return controller.PawnHandle();
        });
    return WeakObjectRef<Pawn>(pawn ? pawn.Value() : ObjectHandle{});
}

// 생성 호출 helper가 스크립트 구현을 부르지 못했으면 구현 없음으로 본다(14.5절 — AID98): 객체·
// 함수마다 한 번 Warning이다. 부르지 못했으면 참이다. 스크립트의 `base.` 호출은 구현 안에서 C++
// 본문으로 가므로 여기서 실패로 보지 않는다.
bool ScriptCallFailed(BtScriptTask& task, BtScriptTaskFunction function,
                      const ScriptCallOutcome<void>& outcome) noexcept {
    if (outcome.called) {
        return false;
    }

    BtScriptCallState& call = task.CallState();
    const uint32 bit = 1u << static_cast<uint32>(function);
    if ((call.callFailedWarned & bit) == 0) {
        call.callFailedWarned |= bit;
        Log::Warning(LogBehaviorTree,
                     "Behavior tree script node {Node} could not run {Function} ({Error}); it is "
                     "treated as not implemented",
                     call.node != nullptr ? call.node->NodeName() : StringView(),
                     ScriptTaskFunctionNames[static_cast<usize>(function)],
                     ErrorCodeName(outcome.reason));
    }

    return true;
}

// 고른 실행 함수의 스크립트 구현을 부른다. 부르지 못했으면 참이다.
bool InvokeScriptExecute(BtScriptTask& task, ScriptCallPick pick) noexcept {
    BtScriptCallState& call = task.CallState();
    if (pick == ScriptCallPick::Ai) {
        const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveExecuteAi(
            task, WeakObjectRef<AiController>(call.ownerController), ScriptTaskPawn(call));
        return ScriptCallFailed(task, BtScriptTaskFunction::ExecuteAi, outcome);
    }

    const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveExecute(
        task, WeakObjectRef<Actor>(call.ownerActor));
    return ScriptCallFailed(task, BtScriptTaskFunction::Execute, outcome);
}

bool InvokeScriptAbort(BtScriptTask& task, ScriptCallPick pick) noexcept {
    BtScriptCallState& call = task.CallState();
    if (pick == ScriptCallPick::Ai) {
        const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveAbortAi(
            task, WeakObjectRef<AiController>(call.ownerController), ScriptTaskPawn(call));
        return ScriptCallFailed(task, BtScriptTaskFunction::AbortAi, outcome);
    }

    const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveAbort(
        task, WeakObjectRef<Actor>(call.ownerActor));
    return ScriptCallFailed(task, BtScriptTaskFunction::Abort, outcome);
}

void InvokeScriptTick(BtScriptTask& task, ScriptCallPick pick, float deltaSeconds) noexcept {
    BtScriptCallState& call = task.CallState();
    if (pick == ScriptCallPick::Ai) {
        const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveTickAi(
            task, WeakObjectRef<AiController>(call.ownerController), ScriptTaskPawn(call),
            deltaSeconds);
        static_cast<void>(ScriptCallFailed(task, BtScriptTaskFunction::TickAi, outcome));
        return;
    }

    const auto outcome = GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveTick(
        task, WeakObjectRef<Actor>(call.ownerActor), deltaSeconds);
    static_cast<void>(ScriptCallFailed(task, BtScriptTaskFunction::Tick, outcome));
}

// template 만들기 실패 결과다(로그는 부르는 쪽이 먼저 남긴다).
CreatedScriptNode RejectScriptNode() noexcept {
    return CreatedScriptNode::Failure(ErrorCode::InvalidArgument);
}

} // namespace

// --- 에셋 노드 ---

BtTaskScriptNode::BtTaskScriptNode(Allocator& allocator) noexcept
    : BtTaskNode(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      customDescription(allocator)
#endif
{
    static_cast<void>(nodeName.TryAssign("Script Task"));
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskScriptNode::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    if (scriptClass.IsNull()) {
        Log::Error(LogBehaviorTree, "Behavior tree script node {Node} has no script class",
                   context.NodeName());
        return RejectScriptNode();
    }

    const TypeId base = TypeIdOf<BtScriptTask>();
    if (scriptClass.Id() == base) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree script node {Node} must use a Sparks class derived from {Base}",
                   context.NodeName(), ScriptTaskBaseName);
        return RejectScriptNode();
    }

    // 함수 ID는 늘 등록된 C++ 기반에서 찾는다(14.4절 — 기반에 선언된 재정의 가능 함수인지 본다).
    Guid functionIds[ScriptTaskFunctionCount];
    for (usize index = 0; index < ScriptTaskFunctionCount; ++index) {
        auto found = context.Types().FindFunctionByName(base, ScriptTaskFunctionNames[index]);
        const bool usable = found &&
                            (found.Value().Schema().flags &
                             static_cast<uint32>(FunctionFlags::ScriptOverridable)) != 0 &&
                            found.Value().Owner().Id() == base;
        if (!usable) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree script node {Node} cannot find the overridable function "
                       "{Function} on {Base}",
                       context.NodeName(), ScriptTaskFunctionNames[index], ScriptTaskBaseName);
            return RejectScriptNode();
        }

        functionIds[index] = found.Value().Schema().id;
    }

    // CustomDescription은 편집기 데이터다(쿠킹 실행 노드는 기본 설명 — UE GetStaticDescription).
    String description(context.NodeAllocator());
#if ROCKS_WITH_EDITOR_DATA
    if (auto assigned = description.TryAssign(customDescription.View()); !assigned) {
        return CreatedScriptNode::Failure(assigned.Error());
    }
#endif

    return context.MakeNode<BtRuntimeScriptTask>(scriptClass.Id(), tickInterval, functionIds,
                                                 Move(description));
}

// --- 실행 노드 ---

BtRuntimeScriptTask::BtRuntimeScriptTask(TypeId scriptClass, float tickInterval,
                                         const Guid* functionIds, String description) noexcept
    : scriptClass_(scriptClass), tickInterval_(tickInterval), description_(Move(description)) {
    for (usize index = 0; index < ScriptTaskFunctionCount; ++index) {
        functionIds_[index] = functionIds[index];
    }

    // 공유 노드라 표지를 모두 켜고 처리기가 호출 때의 판정으로 거른다(AID86).
    notifyTick_ = true;
    notifyTaskFinished_ = true;
}

ObjectHandle BtRuntimeScriptTask::CreateInstance(BehaviorTreeComponent& owner) const noexcept {
    auto failed = [&](ErrorCode error) noexcept {
        Log::Error(LogBehaviorTree,
                   "Behavior tree {Tree} could not create script node {Node} ({Error})",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(error));
        return ObjectHandle{};
    };

    if (!owner.HasWorld()) {
        return failed(ErrorCode::NotReady);
    }

    World& world = owner.GetWorld();

    // 클래스는 instance 만들기 때 World 타입으로 푼다(AID90 — 등록·기반 파생 확인).
    {
        auto lease = ClassRef<BtScriptTask>(scriptClass_).Resolve(world.Objects().Types());
        if (!lease) {
            return failed(lease.Error());
        }
    }

    auto made = world.CreateScriptObject(scriptClass_, owner.Handle(), ScriptObjectPrepare{});
    if (!made) {
        return failed(made.Error());
    }

    // 생성 루트를 쥔 채 강한 참조를 넣는다(넣기 실패면 되돌린다 — AID95).
    const ObjectHandle handle = made.Value().Handle();
    if (auto added = owner.AddScriptNodeObject(handle); !added) {
        world.DestroyScriptObject(handle);
        return failed(added.Error());
    }

    return handle;
}

void BtRuntimeScriptTask::BindInstance(BehaviorTreeComponent& owner, uint8* memory,
                                       BtScriptTask& task) const noexcept {
    World& world = owner.GetWorld();
    BtScriptCallState& call = task.CallState();
    call.world = &world;
    call.component = owner.Handle();
    call.node = this;
    const int32 instance = owner.FindInstanceOwningMemory(memory);
    const BtInstance* info = instance >= 0 ? owner.Instance(static_cast<usize>(instance)) : nullptr;
    call.instanceIdIndex = info != nullptr ? info->instanceIdIndex : 0;
    if (info == nullptr) {
        // memory는 늘 stack instance 안이다(push 뒤 초기화) — 못 찾으면 상태 조회가 틀린다.
        Log::Error(LogBehaviorTree,
                   "Behavior tree {Tree} script node {Node} could not find its tree instance",
                   OwnerTemplate().AssetName(), NodeName());
    }
    call.ownerActor = owner.GetOwner();
    const bool controller =
        world.With<AiController>(call.ownerActor, [](AiController&) noexcept {}).IsOk();
    call.ownerController = controller ? call.ownerActor : ObjectHandle{};
    call.storeFinishResult = false;
    call.isAborting = false;
}

void BtRuntimeScriptTask::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                           BtMemoryInit reason) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Initialize(memory, reason);
    if (reason == BtMemoryInit::Initialize) {
        state.instance = CreateInstance(owner);
    }

    if (state.instance.IsNull()) {
        return;
    }

    // 되살림은 보관한 같은 객체다(호출 상태는 다시 채운다 — 14.4절).
    auto bound = WithScriptTask(owner, state.instance, [&](BtScriptTask& task) noexcept {
        BindInstance(owner, memory, task);
    });
    if (!bound) {
        ReportMissingInstance(owner, state, bound.Error());
    }
}

void BtRuntimeScriptTask::ReportMissingInstance(BehaviorTreeComponent& owner,
                                                BtScriptNodeMemory& state,
                                                ErrorCode error) const noexcept {
    if (state.instance.IsNull() || state.missingReported) {
        return;
    }

    state.missingReported = true;
    Log::Error(LogBehaviorTree, "Behavior tree {Tree} could not use script node {Node} ({Error})",
               OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(error));
    static_cast<void>(owner);
}

void BtRuntimeScriptTask::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                        BtMemoryClear reason) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);
    if (state.instance.IsNull() || !owner.HasWorld()) {
        return;
    }

    World& world = owner.GetWorld();
    if (reason == BtMemoryClear::StoreSubtree) {
        // 객체는 남기고 대기 중 비동기만 끊는다(UE는 보관 때도 OnInstanceDestroyed).
        world.CancelPendingScriptCalls(state.instance);
        return;
    }

    const ObjectHandle handle = state.instance;
    state.instance = ObjectHandle{};

    // 보관 사본·탐색 되돌림 사본이 같은 handle을 가질 수 있다 — 목록에 있던 것만 파괴한다(AID96).
    if (!owner.RemoveScriptNodeObject(handle)) {
        return;
    }

    // 미룬 파괴 동안 남은 호출이 template을 쓰지 않게 호출 상태를 먼저 비운다(AID93).
    static_cast<void>(WithScriptTask(owner, handle, [](BtScriptTask& task) noexcept {
        task.CallState() = BtScriptCallState{};
    }));
    world.DestroyScriptObject(handle);
}

BtNodeResult BtRuntimeScriptTask::ExecuteTask(BehaviorTreeComponent& owner,
                                              uint8* memory) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);
    auto done = WithScriptTask(owner, state.instance, [&](BtScriptTask& task) noexcept {
        BtScriptCallState& call = task.CallState();
        const ScriptCallPick execute = PickScriptCall(
            task, functionIds_, BtScriptTaskFunction::ExecuteAi, BtScriptTaskFunction::Execute);
        const bool ticks =
            ScriptOverrides(task, functionIds_[static_cast<usize>(BtScriptTaskFunction::TickAi)],
                            BtScriptTaskFunction::TickAi) ||
            ScriptOverrides(task, functionIds_[static_cast<usize>(BtScriptTaskFunction::Tick)],
                            BtScriptTaskFunction::Tick);

        // UE ExecuteTask(BTTask_BlueprintBase.cpp:47–70): 실행·tick 구현이 있으면 latent다.
        call.currentCallResult = execute != ScriptCallPick::None || ticks ? BtNodeResult::InProgress
                                                                          : BtNodeResult::Failed;
        call.isAborting = false;
        if (execute == ScriptCallPick::Ai || execute == ScriptCallPick::Generic) {
            call.storeFinishResult = true;
            if (InvokeScriptExecute(task, execute)) {
                call.currentCallResult = BtNodeResult::Failed;
            }

            call.storeFinishResult = false;
        }

        return call.currentCallResult;
    });
    if (!done) {
        ReportMissingInstance(owner, state, done.Error());
        return BtNodeResult::Failed;
    }

    return done.Value();
}

BtNodeResult BtRuntimeScriptTask::AbortTask(BehaviorTreeComponent& owner,
                                            uint8* memory) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);
    if (!state.instance.IsNull() && owner.HasWorld()) {
        owner.GetWorld().CancelPendingScriptCalls(state.instance);
    }

    auto done = WithScriptTask(owner, state.instance, [&](BtScriptTask& task) noexcept {
        // UE AbortTask(:72–98): 중단 구현이 있으면 FinishAbort까지 latent 중단이다.
        BtScriptCallState& call = task.CallState();
        const ScriptCallPick abort = PickScriptCall(
            task, functionIds_, BtScriptTaskFunction::AbortAi, BtScriptTaskFunction::Abort);
        call.currentCallResult =
            abort != ScriptCallPick::None ? BtNodeResult::InProgress : BtNodeResult::Aborted;
        call.isAborting = true;
        if (abort == ScriptCallPick::Ai || abort == ScriptCallPick::Generic) {
            call.storeFinishResult = true;
            if (InvokeScriptAbort(task, abort)) {
                call.currentCallResult = BtNodeResult::Aborted;
            }

            call.storeFinishResult = false;
        }

        return call.currentCallResult;
    });
    if (!done) {
        ReportMissingInstance(owner, state, done.Error());
        return BtNodeResult::Aborted;
    }

    return done.Value();
}

void BtRuntimeScriptTask::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                                   float deltaSeconds) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);
    auto done = WithScriptTask(owner, state.instance, [&](BtScriptTask& task) noexcept {
        const ScriptCallPick tick = PickScriptCall(task, functionIds_, BtScriptTaskFunction::TickAi,
                                                   BtScriptTaskFunction::Tick);
        if (tick == ScriptCallPick::None) {
            return;
        }

        // UE FIntervalCountdown(AITypes.h:591–633): 간격이 0 이하면 매 tick 그 dt, 아니면 남은
        // 시간이 0 이하가 될 때 지난 시간(interval − 남은 시간)으로 부른다.
        float elapsed = deltaSeconds;
        if (tickInterval_ > 0.0f) {
            state.tickTimeLeft -= deltaSeconds;
            if (state.tickTimeLeft > 0.0f) {
                return;
            }

            elapsed = tickInterval_ - state.tickTimeLeft;
        }

        if (tick != ScriptCallPick::AiOnly) {
            InvokeScriptTick(task, tick, elapsed);
        }

        // UE TickTask(BTTask_BlueprintBase.cpp:102–116)는 부른 뒤 Reset한다 — tick 안
        // FinishExecute의 OnTaskFinished 0을 덮어 다음 실행의 첫 tick도 간격 하나를 기다린다.
        // tick 단계는 위상 변경을 미루므로(SuspendScope) memory는 그대로다.
        if (tickInterval_ > 0.0f) {
            state.tickTimeLeft = tickInterval_;
        }
    });
    if (!done) {
        ReportMissingInstance(owner, state, done.Error());
    }
}

void BtRuntimeScriptTask::OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                         BtNodeResult result) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);

    // UE OnTaskFinished(:119–129): 다시 실행되면 첫 tick에 바로 부른다.
    state.tickTimeLeft = 0.0f;
    if (result != BtNodeResult::InProgress && !state.instance.IsNull() && owner.HasWorld()) {
        owner.GetWorld().CancelPendingScriptCalls(state.instance);
    }
}

Result<void> BtRuntimeScriptTask::StaticDescription(String& out) const noexcept {
    // UE GetStaticDescription: CustomDescription이 있으면 그것, 아니면 기본(클래스 이름).
    if (!description_.IsEmpty()) {
        return out.TryAppend(description_.View());
    }

    return BtRuntimeTask::StaticDescription(out);
}

} // namespace rocks
