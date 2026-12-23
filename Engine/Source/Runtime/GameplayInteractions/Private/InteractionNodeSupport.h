#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>
#include <StateTree/StateTreeBuildContext.h>
#include <Tags/Tag.h>

// 상호작용 노드가 같이 쓰는 것이다(Docs/Design/SmartObject 6.5절).
namespace rocks {

class StateTreeExecutionContext;

// 지금 World의 Smart Object 저장소다. World가 만들지 않았으면 nullptr이다.
SmartObjectSubsystem* InteractionObjects(const StateTreeExecutionContext& context) noexcept;

// slot이 있으면 그 저장소다. 비었으면 Error, 없어진 자리면 Warning 뒤 nullptr이다.
SmartObjectSubsystem* OpenInteractionSlot(const StateTreeExecutionContext& context,
                                          const StateTreeRuntimeNode& node,
                                          SmartObjectSlotHandle slot) noexcept;

// 노드의 일이 error로 실패했다고 알린다. action은 "change a slot tag" 같은 정적 글이다.
void LogInteractionFailure(const StateTreeExecutionContext& context,
                           const StateTreeRuntimeNode& node, StringView action,
                           ErrorCode error) noexcept;

// 노드의 태그 member가 비었으면 Error 뒤 InvalidArgument다.
Result<void> CheckInteractionTag(const StateTreeBuildContext& context, const tags::Tag& tag,
                                 StringView member) noexcept;

// timing이 나갈 때의 일이고, 이번 나가기가 그때인지다. handleExternalStopAsFailure면 밖에서 멈춘
// tree도 실패다.
template <class Timing>
bool RunsOnInteractionExit(Timing timing, const StateTreeTransitionResult& transition,
                           bool handleExternalStopAsFailure) noexcept {
    const bool failed =
        transition.currentRunStatus == StateTreeRunStatus::Failed ||
        (handleExternalStopAsFailure && transition.currentRunStatus == StateTreeRunStatus::Stopped);
    return timing == Timing::OnExit || (timing == Timing::OnExitFailed && failed) ||
           (timing == Timing::OnExitSucceeded && !failed);
}

// 나갈 때 하는 일인지다. 그런 노드는 나가기 전에 binding을 다시 읽는다.
template <class Timing>
constexpr bool IsInteractionExitTiming(Timing timing) noexcept {
    return timing == Timing::OnExit || timing == Timing::OnExitFailed ||
           timing == Timing::OnExitSucceeded;
}

// World 접근이 있어야 하는 실행 노드를 만든다.
template <class Node, class... Args>
Result<UniquePtr<StateTreeRuntimeNode>> MakeInteractionNode(StateTreeBuildContext& context,
                                                            Args&&... args) noexcept {
    if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(needed.Error());
    }

    return context.MakeNode<Node>(Forward<Args>(args)...);
}

} // namespace rocks
