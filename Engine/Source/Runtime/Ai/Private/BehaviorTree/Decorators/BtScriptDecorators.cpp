#include "../../AiLog.h"
#include "../Script/BtScriptKeys.h"
#include "BtRuntimeScriptDecorator.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.generated.h>
#include <Ai/BehaviorTree/Script/BtScriptDecorator.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardLayout.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Object/ScriptProxy.h>
#include <Object/TypeLease.h>

// Sparks 스크립트 decorator 노드다(UE BTDecorator_BlueprintBase — Docs/Design/AiRuntime 14.7절):
// 에셋 노드의 template 만들기, 조건, 통지, 관찰 tick의 중단 판정.
namespace rocks {

namespace {

// 재정의 가능 함수 이름이다(BtScriptDecoratorFunction 순서).
constexpr StringView ScriptDecoratorFunctionNames[] = {"PerformConditionCheck",
                                                       "PerformConditionCheckAi",
                                                       "ReceiveExecutionStart",
                                                       "ReceiveExecutionStartAi",
                                                       "ReceiveExecutionFinish",
                                                       "ReceiveExecutionFinishAi",
                                                       "ReceiveObserverActivated",
                                                       "ReceiveObserverActivatedAi",
                                                       "ReceiveObserverDeactivated",
                                                       "ReceiveObserverDeactivatedAi",
                                                       "ReceiveTick",
                                                       "ReceiveTickAi"};
static_assert(sizeof(ScriptDecoratorFunctionNames) / sizeof(ScriptDecoratorFunctionNames[0]) ==
              static_cast<usize>(BtScriptDecoratorFunction::Count));
static_assert(static_cast<usize>(BtScriptDecoratorFunction::Count) <=
              BtScriptBinding::MaxFunctions);

} // namespace

// --- 에셋 노드 ---

BtDecoratorScriptNode::BtDecoratorScriptNode(Allocator& allocator) noexcept
    : BtDecorator(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      customDescription(allocator)
#endif
{
    static_cast<void>(nodeName.TryAssign("Script Decorator"));
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorScriptNode::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;

    const BtScriptBase base{"BtScriptDecorator", TypeIdOf<BtScriptDecorator>(),
                            ScriptDecoratorFunctionNames};
    auto binding = BtScriptBinding::Make(context, base, scriptClass.Id(), scriptValues);
    if (!binding) {
        return Created::Failure(binding.Error());
    }

    // CustomDescription은 편집기 데이터다(쿠킹 실행 노드는 기본 설명).
    String description(context.NodeAllocator());
#if ROCKS_WITH_EDITOR_DATA
    if (auto assigned = description.TryAssign(customDescription.View()); !assigned) {
        return Created::Failure(assigned.Error());
    }
#endif

    return context.MakeNode<BtRuntimeScriptDecorator>(Move(binding.Value()), Move(description),
                                                      checkConditionOnlyBlackboardChanges);
}

// --- 실행 노드 ---

BtRuntimeScriptDecorator::BtRuntimeScriptDecorator(BtScriptBinding binding, String description,
                                                   bool checkOnlyChanges) noexcept
    : binding_(Move(binding)), description_(Move(description)),
      checkOnlyChanges_(checkOnlyChanges) {
    notifyBecomeRelevant_ = true;
    notifyCeaseRelevant_ = true;
    notifyTick_ = true;
    notifyActivation_ = true;
    notifyDeactivation_ = true;
}

void BtRuntimeScriptDecorator::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                                BtMemoryInit reason) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Initialize(memory, reason);
    binding_.InitializeInstance(owner, *this, memory, state, reason);
}

void BtRuntimeScriptDecorator::CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                                             BtMemoryClear reason) const noexcept {
    binding_.CleanupInstance(owner, BtNodeMemory<BtScriptNodeMemory>::Get(memory), reason);
}

bool BtRuntimeScriptDecorator::EvaluateCondition(BtScriptNode& script,
                                                 BtScriptPick pick) const noexcept {
    if (pick != BtScriptPick::Ai && pick != BtScriptPick::Generic) {
        // 구현이 없으면 거짓이다(UE CurrentCallResult = false).
        return false;
    }

    auto outcome = binding_.Invoke(
        script, pick, BtScriptDecoratorFunction::Condition,
        [&](const auto& controller, const auto& pawn) noexcept {
            return GeneratedType<BtScriptDecorator>::RocksScriptCall_PerformConditionCheckAi(
                script, controller, pawn);
        },
        [&](const auto& actor) noexcept {
            return GeneratedType<BtScriptDecorator>::RocksScriptCall_PerformConditionCheck(script,
                                                                                           actor);
        });
    if (!outcome.called) {
        return false;
    }

    BtScriptCallState& call = script.CallState();
    const Result<bool>& condition = *outcome.value;
    if (condition) {
        call.warned &= static_cast<uint8>(~BtScriptCallState::ReportedConditionError);
        return condition.Value();
    }

    // 관찰 tick이 매번 부르므로 다음 성공까지 한 번만 남긴다(AID83).
    if ((call.warned & BtScriptCallState::ReportedConditionError) == 0) {
        call.warned |= BtScriptCallState::ReportedConditionError;
        Log::Error(LogBehaviorTree,
                   "Behavior tree script decorator {Node} condition failed ({Error})", NodeName(),
                   ErrorCodeName(condition.Error()));
    }

    return false;
}

bool BtRuntimeScriptDecorator::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                          uint8* memory) const noexcept {
    bool result = false;
    static_cast<void>(
        binding_.With(owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
                      [&](BtScriptNode& script) noexcept {
                          result = EvaluateCondition(
                              script, binding_.Pick(script, BtScriptDecoratorFunction::Condition));
                      }));
    return result;
}

void BtRuntimeScriptDecorator::OnNodeActivation(BtSearchData& search) const noexcept {
    BehaviorTreeComponent& owner = search.Owner();
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(search.NodeMemory(*this)),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptDecoratorFunction::ExecutionStart,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<
                        BtScriptDecorator>::RocksScriptCall_ReceiveExecutionStartAi(script,
                                                                                    controller,
                                                                                    pawn);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveExecutionStart(
                        script, actor);
                });
        }));
}

void BtRuntimeScriptDecorator::OnNodeDeactivation(BtSearchData& search,
                                                  BtNodeResult result) const noexcept {
    BehaviorTreeComponent& owner = search.Owner();
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(search.NodeMemory(*this)),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptDecoratorFunction::ExecutionFinish,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<
                        BtScriptDecorator>::RocksScriptCall_ReceiveExecutionFinishAi(script,
                                                                                     controller,
                                                                                     pawn, result);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveExecutionFinish(
                        script, actor, result);
                });
        }));
}

void BtRuntimeScriptDecorator::OnBecomeRelevant(BehaviorTreeComponent& owner,
                                                uint8* memory) const noexcept {
    BtScriptNodeMemory& state = BtNodeMemory<BtScriptNodeMemory>::Get(memory);
    static_cast<void>(binding_.With(owner, *this, state, [&](BtScriptNode& script) noexcept {
        binding_.Notify(
            script, BtScriptDecoratorFunction::ObserverActivated,
            [&](const auto& controller, const auto& pawn) noexcept {
                return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveObserverActivatedAi(
                    script, controller, pawn);
            },
            [&](const auto& actor) noexcept {
                return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveObserverActivated(
                    script, actor);
            });
        ObserveKeys(owner, script, state.instance);
    }));
}

void BtRuntimeScriptDecorator::OnCeaseRelevant(BehaviorTreeComponent& owner,
                                               uint8* memory) const noexcept {
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
        [&](BtScriptNode& script) noexcept {
            static_cast<void>(owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
                blackboard.UnregisterObserversFrom(&script);
            }));
            binding_.Notify(
                script, BtScriptDecoratorFunction::ObserverDeactivated,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<
                        BtScriptDecorator>::RocksScriptCall_ReceiveObserverDeactivatedAi(script,
                                                                                         controller,
                                                                                         pawn);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<
                        BtScriptDecorator>::RocksScriptCall_ReceiveObserverDeactivated(script,
                                                                                       actor);
                });
        }));
}

void BtRuntimeScriptDecorator::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                        float deltaSeconds) const noexcept {
    BranchRequest request = BranchRequest::None;
    static_cast<void>(binding_.With(
        owner, *this, BtNodeMemory<BtScriptNodeMemory>::Get(memory),
        [&](BtScriptNode& script) noexcept {
            binding_.Notify(
                script, BtScriptDecoratorFunction::Tick,
                [&](const auto& controller, const auto& pawn) noexcept {
                    return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveTickAi(
                        script, controller, pawn, deltaSeconds);
                },
                [&](const auto& actor) noexcept {
                    return GeneratedType<BtScriptDecorator>::RocksScriptCall_ReceiveTick(
                        script, actor, deltaSeconds);
                });

            // 조건 구현이 없으면 다시 볼 것이 없다(UE GetNeedsTickForConditionChecking).
            const BtScriptPick condition =
                binding_.Pick(script, BtScriptDecoratorFunction::Condition);
            if (condition != BtScriptPick::None &&
                !(checkOnlyChanges_ && script.CallState().hasObservedKeys)) {
                request = JudgeBranch(owner, script, condition);
            }
        }));
    RequestBranch(owner, request);
}

// --- 가지 판정과 blackboard 관찰 ---

BtRuntimeScriptDecorator::BranchRequest
BtRuntimeScriptDecorator::JudgeBranch(BehaviorTreeComponent& owner, BtScriptNode& script,
                                      BtScriptPick condition) const noexcept {
    // UE EvaluateAbortType(BTDecorator_BlueprintBase.cpp:186–222): 실행 중인 가지는 Self·Both일 때
    // 조건이 통과하지 않으면 떠나고, 아닌 가지는 LowerPriority·Both일 때 통과하면 들어간다. 조건이
    // 그대로여도 볼 때마다 요청한다(요청 쪽이 거른다).
    const BtRuntimeNode* node = MyNode();
    const BtFlowAbortMode mode = FlowAbortMode();
    if (node == nullptr || mode == BtFlowAbortMode::None) {
        return BranchRequest::None;
    }

    const bool executing = owner.IsExecutingBranch(*node, ChildIndex());
    const bool observed =
        executing ? mode != BtFlowAbortMode::LowerPriority : mode != BtFlowAbortMode::Self;
    if (!observed) {
        return BranchRequest::None;
    }

    const bool passes = EvaluateCondition(script, condition) != InverseCondition();
    if (executing) {
        return passes ? BranchRequest::None : BranchRequest::Leave;
    }

    return passes ? BranchRequest::Enter : BranchRequest::None;
}

void BtRuntimeScriptDecorator::RequestBranch(BehaviorTreeComponent& owner,
                                             BranchRequest request) const noexcept {
    if (request == BranchRequest::Leave) {
        owner.RequestBranchDeactivation(*this);
    } else if (request == BranchRequest::Enter) {
        owner.RequestBranchActivation(*this, false);
    }
}

void BtRuntimeScriptDecorator::ObserveKeys(BehaviorTreeComponent& owner, BtScriptNode& script,
                                           ObjectHandle object) const noexcept {
    World& world = owner.GetWorld();
    auto type = world.Objects().AcquireType(world.Access(), object);
    script.CallState().hasObservedKeys = type && BtScriptKeys::HasObserved(type.Value());
    if (!script.CallState().hasObservedKeys || FlowAbortMode() == BtFlowAbortMode::None) {
        return;
    }

    Result<void> observed = Result<void>::Success();
    static_cast<void>(owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        if (!blackboard.HasValidAsset()) {
            return;
        }

        Array<BlackboardKey> keys(world.Objects().ObjectAllocator());
        observed =
            BtScriptKeys::CollectObserved(world, object, type.Value(), *blackboard.Layout(), keys);
        for (const BlackboardKey key : keys) {
            // 표지는 실행 노드가 아니라 노드 객체다. 같은 하위 트리를 두 번 쓰면 실행 노드가
            // 하나다(AID110).
            auto registered = blackboard.RegisterObserver(
                key, &script,
                BlackboardObserver::CreateLambda(
                    [this, object](const BlackboardComponent& changed, BlackboardKey) noexcept {
                        return OnObservedKeyChanged(changed, object);
                    }));
            if (!registered && observed) {
                observed = Result<void>::Failure(registered.Error());
            }
        }
    }));

    if (!observed) {
        // 일부 key를 못 보므로 조건 tick이 대신 본다(checkConditionOnlyBlackboardChanges라도).
        script.CallState().hasObservedKeys = false;
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) script decorator ({Node}) could not observe its "
                   "blackboard keys: {Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(observed.Error()));
    }
}

BlackboardNotificationResult
BtRuntimeScriptDecorator::OnObservedKeyChanged(const BlackboardComponent& blackboard,
                                               ObjectHandle object) const noexcept {
    // 객체가 살아 있을 때만 이 실행 노드가 살아 있다 — 객체를 빌리기 전에는 멤버를 보지 않는다.
    if (!blackboard.HasWorld()) {
        return BlackboardNotificationResult::RemoveObserver;
    }

    World& world = blackboard.GetWorld();
    bool judged = false;
    auto called = world.With<BtScriptNode>(object, [&](BtScriptNode& script) noexcept {
        auto done = world.With<BehaviorTreeComponent>(
            script.CallState().component, [&](BehaviorTreeComponent& owner) noexcept {
                judged = true;
                const BtScriptPick condition =
                    binding_.Pick(script, BtScriptDecoratorFunction::Condition);
                if (condition != BtScriptPick::None) {
                    RequestBranch(owner, JudgeBranch(owner, script, condition));
                }
            });
        static_cast<void>(done);
    });
    return called && judged ? BlackboardNotificationResult::ContinueObserving
                            : BlackboardNotificationResult::RemoveObserver;
}

Result<void> BtRuntimeScriptDecorator::StaticDescription(String& out) const noexcept {
    // UE GetStaticDescription: CustomDescription이 있으면 그것, 아니면 기본(클래스 이름).
    if (!description_.IsEmpty()) {
        return out.TryAppend(description_.View());
    }

    return BtRuntimeDecorator::StaticDescription(out);
}

} // namespace rocks
