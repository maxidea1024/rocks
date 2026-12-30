#include "BtRuntimeScriptTask.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptTask.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Object/ScriptProxy.h>

// Sparks 스크립트 task 노드다(UE BTTask_BlueprintBase — Docs/Design/AiRuntime 14.6절): 에셋 노드의
// template 만들기와 실행. 객체 수명과 호출 규칙은 BtScriptBinding이다.
namespace rocks {

namespace {

// 재정의 가능 함수 이름이다(BtScriptTaskFunction 순서).
constexpr StringView ScriptTaskFunctionNames[] = {"ReceiveExecute", "ReceiveExecuteAi",
                                                  "ReceiveAbort",   "ReceiveAbortAi",
                                                  "ReceiveTick",    "ReceiveTickAi"};
static_assert(sizeof(ScriptTaskFunctionNames) / sizeof(ScriptTaskFunctionNames[0]) ==
              static_cast<usize>(BtScriptTaskFunction::Count));

// 고른 실행 함수를 부른다. 부르지 못했으면 거짓이다.
bool InvokeScriptExecute(const BtScriptBinding& binding, BtScriptNode& script,
                         BtScriptPick pick) noexcept {
    return binding
        .Invoke(
            script, pick, BtScriptTaskFunction::Execute,
            [&](const auto& controller, const auto& pawn) noexcept {
                return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveExecuteAi(
                    script, controller, pawn);
            },
            [&](const auto& actor) noexcept {
                return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveExecute(script, actor);
            })
        .called;
}

bool InvokeScriptAbort(const BtScriptBinding& binding, BtScriptNode& script,
                       BtScriptPick pick) noexcept {
    return binding
        .Invoke(
            script, pick, BtScriptTaskFunction::Abort,
            [&](const auto& controller, const auto& pawn) noexcept {
                return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveAbortAi(
                    script, controller, pawn);
            },
            [&](const auto& actor) noexcept {
                return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveAbort(script, actor);
            })
        .called;
}

void InvokeScriptTick(const BtScriptBinding& binding, BtScriptNode& script, BtScriptPick pick,
                      float deltaSeconds) noexcept {
    static_cast<void>(binding.Invoke(
        script, pick, BtScriptTaskFunction::Tick,
        [&](const auto& controller, const auto& pawn) noexcept {
            return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveTickAi(script, controller,
                                                                              pawn, deltaSeconds);
        },
        [&](const auto& actor) noexcept {
            return GeneratedType<BtScriptTask>::RocksScriptCall_ReceiveTick(script, actor,
                                                                            deltaSeconds);
        }));
}

bool IsCallable(BtScriptPick pick) noexcept {
    return pick == BtScriptPick::Ai || pick == BtScriptPick::Generic;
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
    using Created = Result<UniquePtr<BtRuntimeNode>>;

    const BtScriptBase base{"BtScriptTask", TypeIdOf<BtScriptTask>(), ScriptTaskFunctionNames};
    auto binding = BtScriptBinding::Make(context, base, scriptClass.Id(), scriptValues);
    if (!binding) {
        return Created::Failure(binding.Error());
    }

    // CustomDescription은 편집기 데이터다(쿠킹 실행 노드는 기본 설명 — UE GetStaticDescription).
    String description(context.NodeAllocator());
#if ROCKS_WITH_EDITOR_DATA
    if (auto assigned = description.TryAssign(customDescription.View()); !assigned) {
        return Created::Failure(assigned.Error());
    }
#endif

    return context.MakeNode<BtRuntimeScriptTask>(Move(binding.Value()), tickInterval,
                                                 Move(description));
}

// --- 실행 노드 ---

BtRuntimeScriptTask::BtRuntimeScriptTask(BtScriptBinding binding, float tickInterval,
                                         String description) noexcept
    : binding_(Move(binding)), tickInterval_(tickInterval), description_(Move(description)) {
    // 공유 노드라 표지를 모두 켜고 처리기가 호출 때의 판정으로 거른다(AID86).
    notifyTick_ = true;
    notifyTaskFinished_ = true;
}

void BtRuntimeScriptTask::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                           BtMemoryInit reason) const noexcept {
    BtScriptTaskMemory& state = BtNodeMemory<BtScriptTaskMemory>::Initialize(memory, reason);
    binding_.InitializeInstance(owner, *this, memory, state.script, reason);
}

void BtRuntimeScriptTask::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                        BtMemoryClear reason) const noexcept {
    binding_.CleanupInstance(owner, BtNodeMemory<BtScriptTaskMemory>::Get(memory).script, reason);
}

BtNodeResult BtRuntimeScriptTask::ExecuteTask(BehaviorTreeComponent& owner,
                                              uint8* memory) const noexcept {
    BtScriptTaskMemory& state = BtNodeMemory<BtScriptTaskMemory>::Get(memory);
    BtNodeResult result = BtNodeResult::Failed;
    static_cast<void>(binding_.With(owner, *this, state.script, [&](BtScriptNode& script) noexcept {
        BtScriptCallState& call = script.CallState();
        const BtScriptPick execute = binding_.Pick(script, BtScriptTaskFunction::Execute);
        const bool ticks = binding_.Implements(script, BtScriptTaskFunction::Tick);

        // UE ExecuteTask(BTTask_BlueprintBase.cpp:47–70): 실행·tick 구현이 있으면 latent다.
        call.currentCallResult = execute != BtScriptPick::None || ticks ? BtNodeResult::InProgress
                                                                        : BtNodeResult::Failed;
        call.isAborting = false;
        if (IsCallable(execute)) {
            call.storeFinishResult = true;
            if (!InvokeScriptExecute(binding_, script, execute)) {
                call.currentCallResult = BtNodeResult::Failed;
            }

            call.storeFinishResult = false;
        }

        result = call.currentCallResult;
    }));
    return result;
}

BtNodeResult BtRuntimeScriptTask::AbortTask(BehaviorTreeComponent& owner,
                                            uint8* memory) const noexcept {
    BtScriptTaskMemory& state = BtNodeMemory<BtScriptTaskMemory>::Get(memory);
    BtScriptBinding::CancelPendingCalls(owner, state.script);

    BtNodeResult result = BtNodeResult::Aborted;
    static_cast<void>(binding_.With(owner, *this, state.script, [&](BtScriptNode& script) noexcept {
        // UE AbortTask(:72–98): 중단 구현이 있으면 FinishAbort까지 latent 중단이다.
        BtScriptCallState& call = script.CallState();
        const BtScriptPick abort = binding_.Pick(script, BtScriptTaskFunction::Abort);
        call.currentCallResult =
            abort != BtScriptPick::None ? BtNodeResult::InProgress : BtNodeResult::Aborted;
        call.isAborting = true;
        if (IsCallable(abort)) {
            call.storeFinishResult = true;
            if (!InvokeScriptAbort(binding_, script, abort)) {
                call.currentCallResult = BtNodeResult::Aborted;
            }

            call.storeFinishResult = false;
        }

        result = call.currentCallResult;
    }));
    return result;
}

void BtRuntimeScriptTask::TickTask(BehaviorTreeComponent& owner, uint8* memory,
                                   float deltaSeconds) const noexcept {
    BtScriptTaskMemory& state = BtNodeMemory<BtScriptTaskMemory>::Get(memory);
    static_cast<void>(binding_.With(owner, *this, state.script, [&](BtScriptNode& script) noexcept {
        const BtScriptPick tick = binding_.Pick(script, BtScriptTaskFunction::Tick);
        if (tick == BtScriptPick::None) {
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

        if (IsCallable(tick)) {
            InvokeScriptTick(binding_, script, tick, elapsed);
        }

        // UE TickTask(BTTask_BlueprintBase.cpp:102–116)는 부른 뒤 Reset한다 — tick 안
        // FinishExecute의 OnTaskFinished 0을 덮어 다음 실행의 첫 tick도 간격 하나를 기다린다.
        // tick 단계는 위상 변경을 미루므로(SuspendScope) memory는 그대로다.
        if (tickInterval_ > 0.0f) {
            state.tickTimeLeft = tickInterval_;
        }
    }));
}

void BtRuntimeScriptTask::OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                         BtNodeResult result) const noexcept {
    BtScriptTaskMemory& state = BtNodeMemory<BtScriptTaskMemory>::Get(memory);

    // UE OnTaskFinished(:119–129): 다시 실행되면 첫 tick에 바로 부른다.
    state.tickTimeLeft = 0.0f;
    if (result != BtNodeResult::InProgress) {
        BtScriptBinding::CancelPendingCalls(owner, state.script);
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
