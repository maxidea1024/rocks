#pragma once

#include <AnimationGraph/AnimationCallSettings.h>
#include <AnimationGraph/AnimationNodeMemoryLayout.h>
#include <AnimationGraph/AnimationProgramIndex.h>
#include <AnimationGraph/AnimationProgramTables.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <AnimationGraph/RegisteredAnimationNode.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>

namespace rocks {

class AnimationNodeRegistry;
struct AnimationStateMachine;

// 값 노드 하나의 계산이다(Docs/Design/AnimationGraph 13.6절).
struct AnimationValueCommand {
    AnimationValueFn evaluate = nullptr;
    // 노드의 설정이다. 없으면 nullptr이다.
    const void* settings = nullptr;
    Span<const AnimationValueRef> inputs;
    // 결과 자리의 타입이다. 결과는 firstResult부터 이 수만큼 이어진다.
    Span<const AnimationValueType> outputs;
    uint32 firstResult = 0;
    // NodeTypes의 번호다.
    uint32 nodeType = 0;
    // hasState면 ValueStateLayout 안의 자리다.
    usize stateOffset = 0;
    bool hasState = false;
};

// 자세 노드 하나다.
struct AnimationPoseNode {
    AnimationNodeKind kind = AnimationNodeKind::Pose;
    AnimationPoseSpace space = AnimationPoseSpace::Pose;
    uint32 nodeType = 0;
    const void* settings = nullptr;
    // 자세를 주는 노드의 번호다. 모두 이 노드보다 뒤에 있다.
    Span<const uint32> poses;
    Span<const AnimationValueRef> inputs;
    // 값 입력을 구하려면 먼저 계산할 명령이다. 번호가 커지는 순서다.
    Span<const uint32> required;
    // 결과의 종류를 정하는 에셋이다(References의 번호 — AnimationPoseRule::Asset). 종류가 모두
    // 같다. 그런 노드가 아니면 비어 있다.
    Span<const uint32> assets;
    // 노드의 상태와 공유 자료의 자리다(StateLayout, SharedLayout 안).
    usize stateOffset = 0;
    usize sharedOffset = 0;
    // 전이 그래프의 노드면 상태 기계(Machines의 번호)와 전이(그 상태 기계 안에서 0부터 센 번호)다.
    uint32 machine = NoAnimationMachine;
    uint32 transition = NoAnimationTransition;
    // 부르는 노드면 Calls의, 입력 pose면 InputPoses의 번호다.
    uint32 boundary = NoAnimationBoundary;
};

// 다른 그래프를 부르는 노드 하나다(Docs/Design/AnimationGraph 19.3절).
struct AnimationCallNode {
    // Poses의 번호다. 그 노드의 pose 입력과 값 입력이 settings의 두 목록과 순서가 같다.
    uint32 pose = 0;
    const AnimationCallSettings* settings = nullptr;
    // 불린 그래프에서 나온 관성 요청이 그래프의 관성 노드를 만나지 않고 출력까지 갈 수 있는지다.
    bool reachesOutput = false;
};

// 이 그래프를 부른 그래프가 주는 자세다. 출력에 이어진 것만 있다.
struct AnimationInputPoseNode {
    // 그래프에서 하나뿐이고 비어 있지 않다.
    Name name;
    // Poses의 번호다.
    uint32 pose = 0;
};

// 상태 기계 하나다(Docs/Design/AnimationGraph 16.6절).
struct AnimationMachineNode {
    // 그래프에서 하나뿐이고 비어 있지 않다.
    Name name;
    // Poses의 번호다.
    uint32 pose = 0;
    // 상태와 전이다. 엔진만 읽는다.
    const AnimationStateMachine* machine = nullptr;
};

// 실행하는 프로그램이다(Docs/Design/AnimationGraph 3.3·13.6·13.9절). 로드가 확인을 모두 끝냈으므로
// 실행기는 확인 없이 읽는다.
//
// 만든 뒤 바꾸지 않는다. 여러 캐릭터가 여러 스레드에서 함께 읽는다. 만들고 놓는 것은 게임
// 스레드에서 한다. 노드의 모듈을 lease로 쥔다.
class ROCKS_ANIMATIONGRAPH_API AnimationGraphProgram {
public:
    explicit AnimationGraphProgram(Allocator& allocator) noexcept;

    AnimationGraphProgram(const AnimationGraphProgram&) = delete;
    AnimationGraphProgram& operator=(const AnimationGraphProgram&) = delete;

    Span<const RegisteredAnimationNode> NodeTypes() const noexcept {
        return nodeTypes_.View();
    }

    Span<const AnimationReference> References() const noexcept {
        return references_;
    }

    Span<const AnimationProgramParameter> Parameters() const noexcept {
        return parameters_;
    }

    // 파라미터의 기본값이다. Parameters와 순서가 같다.
    Span<const AnimationValueSlot> ParameterDefaults() const noexcept {
        return parameterDefaults_;
    }

    Span<const AnimationValueSlot> Constants() const noexcept {
        return constants_;
    }

    Span<const AnimationValueCommand> Commands() const noexcept {
        return commands_;
    }

    // 첫 원소가 그래프의 출력이다.
    Span<const AnimationPoseNode> Poses() const noexcept {
        return poses_;
    }

    // 상태 기계다. pose 번호가 커지는 순서다.
    Span<const AnimationMachineNode> Machines() const noexcept {
        return machines_;
    }

    // 다른 그래프를 부르는 노드다. pose 번호가 커지는 순서다.
    Span<const AnimationCallNode> Calls() const noexcept {
        return calls_;
    }

    // 부른 그래프가 주는 자세다. pose 번호가 커지는 순서다.
    Span<const AnimationInputPoseNode> InputPoses() const noexcept {
        return inputPoses_;
    }

    // 남은 시간을 셀 노드다(19.6절). 전이 그래프의 노드는 없다. pose 번호가 커지는 순서다.
    Span<const uint32> Players() const noexcept {
        return players_;
    }

    // 이 프로그램의 이름이 든 pool이다. 프로그램보다 오래 산다.
    NamePool& Names() const noexcept {
        return *names_;
    }

    // pose의 노드가 하는 일이다. HasAnimationPoseFunctions가 아닌 종류면 비어 있다.
    const AnimationPoseFunctions& PoseFunctions(const AnimationPoseNode& pose) const noexcept {
        return nodeTypes_[pose.nodeType].type.pose;
    }

    // 그래프의 관성 노드가 받지 못하고 컴포넌트까지 가는 관성 요청이 나올 수 있는지다. 컴포넌트는
    // 이것이 참이면 그래프를 시작할 때부터 지난 pose를 기억한다. 컴포지션의 요청과 불린 그래프의
    // 요청은 세지 않는다(AnimationGraphInstance::UsesComponentInertia).
    bool UsesComponentInertia() const noexcept {
        return usesComponentInertia_;
    }

    // 캐릭터마다 갖는 상태, 연결이 갖는 공유 자료, 값 노드의 상태의 배치다.
    const AnimationNodeMemoryLayout& StateLayout() const noexcept {
        return stateLayout_;
    }

    const AnimationNodeMemoryLayout& SharedLayout() const noexcept {
        return sharedLayout_;
    }

    const AnimationNodeMemoryLayout& ValueStateLayout() const noexcept {
        return valueStateLayout_;
    }

    // 명령 전체의 결과 자리 수다.
    uint32 ResultCount() const noexcept {
        return resultCount_;
    }

    // 명령 하나가 받는 입력 수의 최댓값이다.
    uint32 MaxCommandInputs() const noexcept {
        return maxCommandInputs_;
    }

    // 이름이 같은 파라미터의 번호다. 없으면 파라미터의 수다.
    uint32 FindParameter(Name name) const noexcept;

    // Machines의 machine번째 상태 기계에서 번호가 state인 상태의 이름이다. 편집기가 도는 그래프의
    // 상태를 이름으로 가리킬 때 쓴다(Docs/Design/AnimationGraph 26.4절). 그런 상태가 없거나
    // 분기점이면 빈 이름이다.
    Name FindStateName(uint32 machine, uint32 state) const noexcept;

private:
    friend class AnimationProgramLinker;

    Array<RegisteredAnimationNode> nodeTypes_;
    // 아래 Span과 노드의 설정이 들어 있다.
    FrameArena arena_;
    Span<const AnimationReference> references_;
    Span<const AnimationProgramParameter> parameters_;
    Span<const AnimationValueSlot> parameterDefaults_;
    Span<const AnimationValueSlot> constants_;
    Span<const AnimationValueCommand> commands_;
    Span<const AnimationPoseNode> poses_;
    Span<const AnimationMachineNode> machines_;
    Span<const AnimationCallNode> calls_;
    Span<const AnimationInputPoseNode> inputPoses_;
    Span<const uint32> players_;
    NamePool* names_ = nullptr;
    AnimationNodeMemoryLayout stateLayout_;
    AnimationNodeMemoryLayout sharedLayout_;
    AnimationNodeMemoryLayout valueStateLayout_;
    uint32 resultCount_ = 0;
    uint32 maxCommandInputs_ = 0;
    bool usesComponentInertia_ = false;
};

// 표를 등록된 노드와 맞춰 보고 실행하는 프로그램을 만든다. 실행기가 확인 없이 읽어도 안전하도록
// 표를 모두 확인한다. names는 프로그램보다 오래 살아야 한다.
//
// 오류: 표가 규칙을 어김 CorruptData, 등록되지 않은 노드이거나 노드나 속성의 버전이 다름
// Unsupported (로그로 노드의 키를 알린다), 할당 실패.
ROCKS_ANIMATIONGRAPH_API Result<SharedPtr<const AnimationGraphProgram>>
LinkAnimationProgram(const AnimationProgramTables& tables, const AnimationNodeRegistry& nodes,
                     NamePool& names, Allocator& allocator) noexcept;

// 바이트를 읽어 실행하는 프로그램을 만든다. ReadAnimationProgramTables와 LinkAnimationProgram이다.
//
// 사용 예:
//   auto program = LoadAnimationProgram(bytes, EngineAnimationNodes(), names, allocator);
//   if (!program) { return Result<void>::Failure(program.Error()); }
ROCKS_ANIMATIONGRAPH_API Result<SharedPtr<const AnimationGraphProgram>>
LoadAnimationProgram(Span<const uint8> bytes, const AnimationNodeRegistry& nodes, NamePool& names,
                     Allocator& allocator) noexcept;

} // namespace rocks
