#pragma once

#include "AnimationStateMachine.h"

#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 표를 확인하며 실행하는 프로그램을 채운다(Docs/Design/AnimationGraph 13.9절). 한 번 쓰고 버린다.
class AnimationProgramLinker {
public:
    AnimationProgramLinker(const AnimationProgramTables& tables, const AnimationNodeRegistry& nodes,
                           NamePool& names, Allocator& allocator,
                           AnimationGraphProgram& program) noexcept
        : tables_(tables), nodes_(nodes), names_(names), allocator_(allocator), program_(program),
          resultTypes_(allocator), resultCommands_(allocator), pins_(allocator),
          machines_(allocator), transitionOwners_(allocator) {
    }

    Result<void> Link() noexcept;

private:
    Result<void> LinkNodeTypes() noexcept;
    Result<void> LinkReferences() noexcept;
    Result<void> LinkParameters() noexcept;
    Result<void> LinkConstants() noexcept;
    Result<void> LinkCommands() noexcept;
    Result<void> LinkCommand(uint32 index, AnimationValueCommand& out) noexcept;
    Result<void> LinkPoses() noexcept;
    Result<void> LinkPose(uint32 index, AnimationPoseNode& out) noexcept;
    Result<void> CheckPoseUses(Span<const AnimationPoseNode> poses) noexcept;
    Result<void> CheckPoseSpaces(Span<const AnimationPoseNode> poses) noexcept;
    // 상태 기계의 상태와 전이를 채운다(AnimationProgramMachineLinker.cpp).
    Result<void> LinkMachines() noexcept;
    Result<void> LinkMachine(const AnimationProgramMachine& table, uint32 index) noexcept;
    Result<void> LinkStates(const AnimationProgramMachine& table,
                            AnimationStateMachine& machine) noexcept;
    Result<void> LinkTransitions(const AnimationProgramMachine& table,
                                 AnimationStateMachine& machine) noexcept;
    Result<void> LinkCondition(const AnimationProgramCondition& table,
                               AnimationCondition& out) noexcept;
    // Custom인 전이의 입력이 상태들 뒤에 차례로 이어지는지 본다.
    bool AreGraphInputsValid(const AnimationStateMachine& machine, uint32 stateInputs,
                             usize poseInputs) const noexcept;
    Result<void> FindPlayers() noexcept;
    // 부르는 노드와 입력 pose를 모으고 이름을 확인한다(AnimationProgramCallLinker.cpp).
    Result<void> LinkCalls(Span<AnimationPoseNode> poses) noexcept;
    // 비었거나 '/'가 든 이름이면 CorruptData다.
    Result<void> CheckPathName(Name name) noexcept;
    Result<void> CheckPathNames() noexcept;
    Result<void> ListPlayers() noexcept;
    bool CountsForRemainingTime(const AnimationPoseNode& pose) const noexcept;
    // 전이 그래프의 노드를 전이에 잇고 확인한다(AnimationProgramTransitionLinker.cpp).
    Result<void> LinkTransitionGraphs(Span<AnimationPoseNode> poses) noexcept;
    Result<void> AssignTransitionNodes(Span<AnimationPoseNode> poses, Span<uint32> counts) noexcept;
    bool AreGraphEdgesValid(Span<const AnimationPoseNode> poses) const noexcept;
    Result<void> ListTransitionNodes(Span<uint32> counts) noexcept;
    // 상태 기계마다 상태들의 자세가 어떤 종류인지다.
    Result<void> FindStateSpaces(Span<const AnimationPoseNode> poses,
                                 Array<AnimationPoseSpace>& out) noexcept;
    Result<void> FindComponentInertia(Span<const AnimationPoseNode> poses) noexcept;
    Result<void> CheckRequired() noexcept;
    // 목록 하나를 본다. mark는 목록마다 다르고 1 이상이다.
    bool IsRequiredValid(Span<const uint32> required, Span<const AnimationValueRef> inputs,
                         AnimationValueUse use, uint32 mark, Span<uint32> marks) const noexcept;

    // 노드의 속성을 확인하고 설정을 만든다. 핀은 pins_에 남는다. memory를 주면 거기에 만든다.
    Result<void*> LinkNode(uint32 nodeType, AnimationProgramRange properties,
                           void* memory = nullptr) noexcept;
    // 결과의 종류를 정하는 클립과 블렌드를 한 번씩 찾는다. 하나는 있어야 한다.
    Result<Span<const uint32>> FindPoseAssets(const AnimationNodeType& type,
                                              AnimationProgramRange properties) noexcept;
    // 값 입력이 pins_의 값 입력 핀과 수와 타입이 같은지 본다. resultLimit보다 앞의 결과만 가리킬 수
    // 있다.
    bool CheckInputs(Span<const AnimationValueRef> inputs, uint32 resultLimit) const noexcept;
    // 필요한 명령의 목록이다. 표를 벗어나거나 다른 목록과 겹치면 거짓이다.
    bool FindRequired(AnimationProgramRange range, Span<const uint32>& out) noexcept;
    // 가리키는 값의 타입이다. 표 밖이면 거짓이다.
    bool FindType(AnimationValueRef ref, uint32 resultLimit,
                  AnimationValueType& type) const noexcept;

    const AnimationProgramTables& tables_;
    const AnimationNodeRegistry& nodes_;
    NamePool& names_;
    Allocator& allocator_;
    AnimationGraphProgram& program_;
    Array<AnimationValueType> resultTypes_;
    // 결과 자리를 만드는 명령의 번호다.
    Array<uint32> resultCommands_;
    AnimationNodePinList pins_;
    // 지금까지 읽은 필요 목록의 길이를 더한 것이다.
    usize requiredCount_ = 0;
    // 상태 기계 노드 하나와 LinkPose가 만든 설정이다.
    struct LinkedMachine {
        uint32 pose = 0;
        AnimationStateMachine* machine = nullptr;
        // 상태의 재생 목록과 전이의 노드 목록은 모든 상태 기계를 채운 뒤에 적는다.
        Span<AnimationMachineState> states;
        Span<AnimationMachineTransition> transitions;
    };

    // 표의 전이 하나가 어느 상태 기계의 몇째 전이인지다.
    struct TransitionOwner {
        AnimationMachineTransition* transition = nullptr;
        uint32 machine = 0;
        uint32 index = 0;
    };

    // pose 번호가 커지는 순서다.
    Array<LinkedMachine> machines_;
    // program_.calls_와 같은 배열이다.
    Span<AnimationCallNode> calls_;
    // 표의 전이마다 하나다. 어느 상태 기계에도 없는 전이면 transition이 nullptr이다.
    Array<TransitionOwner> transitionOwners_;
};

} // namespace rocks
