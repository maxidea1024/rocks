#pragma once

#include "AnimationStateMachine.h"

#include <AnimationGraph/AnimationPoseBuffer.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks {

class AnimationEvaluateContext;

// 상태 기계가 전이를 차례로 쌓으며 만드는 결과다(Docs/Design/AnimationGraph 17.6절). 전이 그래프의
// 노드를 이때 평가한다. 오류가 나면 인스턴스가 모든 버퍼를 놓으므로 여기에서 정리하지 않는다.
//
// 순서: 첫 전이가 떠나는 자세를 읽으면 Start, 전이마다 BeginBlend와 EndBlend 또는 EvaluateGraph,
// 마지막에 Finish다.
class AnimationTransitionStack {
public:
    // 섞을 두 자리다. 같은 버퍼일 수 있다.
    struct Blend {
        const AnimationPoseBuffer* from = nullptr;
        AnimationPoseBuffer* out = nullptr;
    };

    explicit AnimationTransitionStack(AnimationEvaluateContext& context) noexcept
        : context_(context) {
    }

    // 상태 기계 노드의 pose 입력 input에서 시작한다.
    void Start(uint32 input) noexcept;

    // 지금까지의 결과와 다음 결과의 자리다. 지금까지의 결과를 다른 노드도 읽으면 새 버퍼에 섞는다.
    // 오류: 할당 실패.
    Result<Blend> BeginBlend() noexcept;
    void EndBlend() noexcept;

    // 전이 그래프의 결과로 바꾼다. target은 들어가는 상태의 pose 입력이다. 같은 전이가 뒤에 또
    // 있으면 repeats다. 그때는 물어보는 평가라서 노드의 상태를 바꾸지 않는다.
    Result<void> EvaluateGraph(const AnimationMachineTransition& transition, uint32 target,
                               bool repeats) noexcept;

    // 지금까지의 결과를 상태 기계 노드의 결과로 삼는다.
    void Finish() noexcept;

private:
    static constexpr uint32 NoBuffer = NumericLimits<uint32>::Max();

    // 전이 그래프의 node가 buffer를 그대로 결과로 삼는다.
    void Share(uint32 node, uint32 buffer) noexcept;
    // 다시 평가할 때도 바깥의 저장한 pose를 읽을 수 있게 읽는 수를 더한다.
    void KeepSavedPoses(const AnimationMachineTransition& transition) noexcept;
    void Replace(uint32 buffer) noexcept;

    AnimationEvaluateContext& context_;
    // 지금까지의 결과다. 이 스택이 읽는 수를 하나 갖는다.
    uint32 current_ = NoBuffer;
    // BeginBlend가 준 자리다.
    uint32 next_ = NoBuffer;
};

} // namespace rocks
