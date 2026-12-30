#include "../GameplayStateTreeLog.h"
#include "StateTreeScriptHost.h"
#include "StateTreeScriptInstance.h"
#include "StateTreeScriptNodeSetup.h"
#include "StateTreeScriptRuntimeTask.h"

#include <Core/Text/NamePool.h>
#include <GameplayStateTree/Script/StateTreeScriptCondition.h>
#include <GameplayStateTree/Script/StateTreeScriptConsideration.h>
#include <GameplayStateTree/Script/StateTreeScriptEvaluator.h>
#include <GameplayStateTree/Script/StateTreeScriptNodeBase.h>
#include <GameplayStateTree/Script/StateTreeScriptReference.h>
#include <GameplayStateTree/Script/StateTreeScriptTask.h>
#include <GameplayStateTree/Script/StateTreeScriptTaskInstanceData.generated.h>
#include <GameplayStateTree/StateTreeActorContext.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/FindAiController.h>
#include <Object/ObjectRegistry.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/Actor.h>
#include <World/World.h>

// 스크립트 노드 기반의 C++ 본문이다(Docs/Design/StateTree 13.3·13.6·13.8절). 재정의 가능 함수의
// 본문은 비어 있다. 실행 노드는 재정의가 있을 때만 부르고, 스크립트의 base. 호출만 여기로 온다.
namespace rocks {

namespace {

// 객체의 노드가 돌고 있으면 그 노드의 문맥으로 action(context, host)을 부르고 참이다.
template <class Action>
bool RunHost(const StateTreeScriptCallState& call, Action&& action) noexcept {
    // 부르는 동안 이 객체의 문맥이 비워질 수 있어 사본으로 부른다.
    const StateTreeScriptHost* const host = call.host;
    if (StateTreeExecutionContext* const evaluation = call.evaluation; evaluation != nullptr) {
        action(*evaluation, *host);
        return true;
    }

    const StateTreeWeakExecutionContext context = call.context;
    return context.Run([&](StateTreeExecutionContext& now) noexcept { action(now, *host); });
}

// RunHost와 같고, 노드가 돌지 않으면 Warning이다.
template <class Action>
bool CallHost(const StateTreeScriptCallState& call, StringView function, Action&& action) noexcept {
    const bool ran = RunHost(call, action);
    if (!ran) {
        Log::Warning(LogGameplayStateTree,
                     "State Tree script node {Node} called {Function} while it is not running",
                     call.node != nullptr ? call.node->NodeName() : StringView("(none)"), function);
    }

    return ran;
}

void ReportMissing(const StateTreeExecutionContext& context, StringView table,
                   StringView name) noexcept {
    Log::Warning(
        LogGameplayStateTree, "State Tree ({Asset}) script node {Node} has no {Table} named {Name}",
        context.CurrentTemplate()->AssetName(), context.CurrentNode()->NodeName(), table, name);
}

} // namespace

void StateTreeScriptHost::PullOutputs(StateTreeExecutionContext&) const noexcept {
}

StateTreeScriptNodeBase::StateTreeScriptNodeBase(Allocator&) noexcept {
}

void StateTreeScriptNodeBase::SendEvent(const tags::Tag& tag) noexcept {
    Send("SendEvent", tag, {});
}

void StateTreeScriptNodeBase::SendEventWithOrigin(const tags::Tag& tag,
                                                  StringView origin) noexcept {
    Send("SendEventWithOrigin", tag, origin);
}

void StateTreeScriptNodeBase::Send(StringView function, tags::Tag tag, StringView origin) noexcept {
    static_cast<void>(CallHost(
        call_, function,
        [&](StateTreeExecutionContext& now, const StateTreeScriptHost& host) noexcept {
            Name from;
            if (!origin.IsEmpty()) {
                // Sparks에는 Name이 없어 글을 World의 이름 pool에 넣는다.
                NamePool* const names = StateTreeWorldAccess::Of(now).GetWorld().Objects().Names();
                auto interned = names != nullptr ? names->TryIntern(origin)
                                                 : Result<Name>::Failure(ErrorCode::NotReady);
                if (!interned) {
                    Log::Error(LogGameplayStateTree,
                               "State Tree ({Asset}) script node {Node} could not send an "
                               "event from {Origin} ({Code})",
                               now.CurrentTemplate()->AssetName(), now.CurrentNode()->NodeName(),
                               origin, ErrorCodeName(interned.Error()));
                    return;
                }

                from = interned.Value();
            }

            host.PullOutputs(now);
            // 거부하면 tree가 까닭을 남긴다.
            static_cast<void>(now.SendEvent(tag, {}, from));
        }));
}

void StateTreeScriptNodeBase::RequestTransition(StringView link,
                                                StateTreeTransitionPriority priority) noexcept {
    static_cast<void>(CallHost(
        call_, "RequestTransition",
        [&](StateTreeExecutionContext& now, const StateTreeScriptHost& host) noexcept {
            // 약한 문맥의 요청은 대기열에 들어가므로 여기서 거부한다(SRD37).
            if (StateTreeIsEvaluationNode(now.CurrentNode()->Kind())) {
                Log::Error(LogGameplayStateTree,
                           "State Tree ({Asset}) script node {Node} can't request a "
                           "transition while it is evaluated",
                           now.CurrentTemplate()->AssetName(), now.CurrentNode()->NodeName());
                return;
            }

            const auto* const found = host.Setup().FindLink(link);
            if (found == nullptr) {
                ReportMissing(now, "state link", link);
                return;
            }

            host.PullOutputs(now);
            now.RequestTransition(found->target.state, priority, found->target.fallback);
        }));
}

WeakObjectRef<Actor> StateTreeScriptNodeBase::OwnerActor() const noexcept {
    ObjectHandle actor;
    static_cast<void>(
        RunHost(call_, [&](StateTreeExecutionContext& now, const StateTreeScriptHost&) noexcept {
            const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(now);
            const StateTreeActorContext context(
                access, FindAiController(access.GetWorld(), access.Owner()));
            actor = context.ControlledActor();
        }));
    return WeakObjectRef<Actor>(actor);
}

WeakObjectRef<AiController> StateTreeScriptNodeBase::OwnerController() const noexcept {
    ObjectHandle controller;
    static_cast<void>(
        RunHost(call_, [&](StateTreeExecutionContext& now, const StateTreeScriptHost&) noexcept {
            const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(now);
            controller = FindAiController(access.GetWorld(), access.Owner());
        }));
    return WeakObjectRef<AiController>(controller);
}

template <class Action>
bool StateTreeScriptNodeBase::UseReference(StringView function, StringView name,
                                           Action&& action) const noexcept {
    bool done = false;
    static_cast<void>(
        CallHost(call_, function,
                 [&](StateTreeExecutionContext& now, const StateTreeScriptHost& host) noexcept {
                     const StateTreeScriptHost::References found = host.FindReferences(now);
                     const usize index = found.object->FindReference(name);
                     if (index == StateTreeScriptInstance::NoReference) {
                         ReportMissing(now, "reference", name);
                         return;
                     }

                     // 필드를 쓰면서 부르는 통지가 이 노드를 나가게 할 수 있어 사본으로 옮긴다.
                     const StateTreeParameterRef reference = found.entries[index].ref;
                     done = action(now, *found.object, reference, index);
                 }));
    return done;
}

bool StateTreeScriptNodeBase::ReadReference(StringView name) noexcept {
    return UseReference("ReadReference", name,
                        [](StateTreeExecutionContext& now, StateTreeScriptInstance& object,
                           const StateTreeParameterRef& reference, usize index) noexcept {
                            return object.ReadReference(now, reference, index);
                        });
}

bool StateTreeScriptNodeBase::WriteReference(StringView name) noexcept {
    return UseReference("WriteReference", name,
                        [](StateTreeExecutionContext& now, StateTreeScriptInstance& object,
                           const StateTreeParameterRef& reference, usize index) noexcept {
                            return object.WriteReference(now, reference, index);
                        });
}

bool StateTreeScriptNodeBase::IsReferenceValid(StringView name) const noexcept {
    return UseReference("IsReferenceValid", name,
                        [](StateTreeExecutionContext& now, StateTreeScriptInstance&,
                           const StateTreeParameterRef& reference,
                           usize) noexcept { return reference.HasValue(now); });
}

StateTreeScriptTask::StateTreeScriptTask(Allocator& allocator) noexcept
    : StateTreeScriptNodeBase(allocator) {
}

void StateTreeScriptTask::ReceiveEnterState(const StateTreeScriptTransition&) noexcept {
}

void StateTreeScriptTask::ReceiveExitState(const StateTreeScriptTransition&) noexcept {
}

void StateTreeScriptTask::ReceiveStateCompleted(StateTreeRunStatus) noexcept {
}

void StateTreeScriptTask::ReceiveTick(float) noexcept {
}

void StateTreeScriptTask::ReceiveDelegate(StringView) noexcept {
}

void StateTreeScriptTask::FinishTask(bool success) noexcept {
    StateTreeScriptCallState& call = CallState();
    const auto finish = [success](StateTreeExecutionContext& now,
                                  const StateTreeScriptHost&) noexcept {
        static_cast<const StateTreeScriptRuntimeTask*>(now.CurrentNode())->Finish(now, success);
    };
    // 돌지 않는 노드의 결과는 다음에 들어갈 때 남지 않게 두지 않는다.
    if (call.collectsStatus || CallHost(call, "FinishTask", finish)) {
        call.runStatus = success ? StateTreeRunStatus::Succeeded : StateTreeRunStatus::Failed;
    }
}

void StateTreeScriptTask::BroadcastDelegate(StringView name) noexcept {
    static_cast<void>(
        CallHost(CallState(), "BroadcastDelegate",
                 [name](StateTreeExecutionContext& now, const StateTreeScriptHost& host) noexcept {
                     const auto& data =
                         *now.InstanceDataAs<StateTreeScriptTaskInstanceData>(*now.CurrentNode());
                     for (const StateTreeScriptDispatcher& entry : data.dispatchers) {
                         if (entry.name.View() == name) {
                             // 듣는 쪽이 이 노드를 나가게 할 수 있어 사본으로 알린다.
                             const StateTreeDelegateDispatcher dispatcher = entry.dispatcher;
                             host.PullOutputs(now);
                             now.BroadcastDelegate(dispatcher);
                             return;
                         }
                     }

                     ReportMissing(now, "dispatcher", name);
                 }));
}

StateTreeScriptCondition::StateTreeScriptCondition(Allocator& allocator) noexcept
    : StateTreeScriptNodeBase(allocator) {
}

Result<bool> StateTreeScriptCondition::ReceiveTestCondition() noexcept {
    return Result<bool>::Success(false);
}

StateTreeScriptConsideration::StateTreeScriptConsideration(Allocator& allocator) noexcept
    : StateTreeScriptNodeBase(allocator) {
}

Result<float> StateTreeScriptConsideration::ReceiveGetScore() noexcept {
    return Result<float>::Success(0.0f);
}

StateTreeScriptEvaluator::StateTreeScriptEvaluator(Allocator& allocator) noexcept
    : StateTreeScriptNodeBase(allocator) {
}

void StateTreeScriptEvaluator::ReceiveTreeStart() noexcept {
}

void StateTreeScriptEvaluator::ReceiveTreeStop() noexcept {
}

void StateTreeScriptEvaluator::ReceiveTick(float) noexcept {
}

} // namespace rocks
