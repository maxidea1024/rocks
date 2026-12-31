#pragma once

#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationPoseBuffer.h>
#include <AnimationGraph/AnimationPoseSpace.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class AnimationAttributeBlender;
class AnimationBlendPlayback;
class AnimationClipPlayback;
class AnimationGraphBinding;
class AnimationGraphUnit;
class AnimationTransitionStack;
class PoseSkeleton;
class RequiredBones;

// pose 노드가 자세를 만들 때 받는 문맥이다(Docs/Design/AnimationGraph 14.7절). 입력의 결과는 이미
// 만들어져 있다.
//
// 노드는 결과를 꼭 한 번 정한다: TakeInput, NewOutput, Evaluate 가운데 하나다(ROCKS_ASSERT).
class ROCKS_ANIMATIONGRAPH_API AnimationEvaluateContext {
public:
    const PoseSkeleton& Bones() const noexcept;
    // 계산할 본이다. 자세의 다른 칸은 읽지도 쓰지도 않는다.
    const RequiredBones& Required() const noexcept;
    const AnimationGraphBinding& Binding() const noexcept;

    // 이 노드가 내는 자세의 종류다.
    AnimationPoseSpace Space() const noexcept;
    AnimationPoseSpace InputSpace(uint32 index) const noexcept;

    // 참이면 root motion을 켠 클립의 root를 고정한다. 슬롯의 재생에는 LocksSlotRoot를 쓴다.
    bool LocksRoot() const noexcept;
    bool LocksSlotRoot() const noexcept;

    // 부르는 쪽이 준 선택이다. isQuery면 상태를 바꾸지 않고, evaluatesCurves가 거짓이면 커브만
    // 비워 둔다.
    const AnimationGraphEvaluation& Options() const noexcept;

    // 유한하지 않은 계산을 버렸다고 알린다(AnimationValueContext::ReportInvalid).
    void ReportInvalid() noexcept;

    // 마지막 갱신에서 pose 입력 index를 평가하기로 했는지다. 거짓이면 읽지 못한다.
    bool IsInputEvaluated(uint32 index) const noexcept;

    // 입력의 결과를 읽는다. 이 함수가 끝날 때까지 유효하다.
    const AnimationPoseBuffer& Input(uint32 index) const noexcept;

    // 입력의 결과를 이 노드의 결과로 삼고 고쳐 쓴다. 그 뒤에는 같은 입력을 다시 읽지 못한다. 다른
    // 노드도 읽을 자세면 복사한다. 오류: 할당 실패.
    Result<AnimationPoseBuffer*> TakeInput(uint32 index) noexcept;

    // 새 결과다. 커브와 속성은 비어 있고, 자세는 계산할 본의 칸을 모두 써야 한다. 오류: 할당 실패.
    Result<AnimationPoseBuffer*> NewOutput() noexcept;

    // 재생하는 자리의 자세와 커브와 속성을 결과로 삼는다. 가산 클립과 블렌드는 차이값이다.
    // 오류: 할당 실패. 계약(ROCKS_ASSERT): 마지막 갱신에서 진행한 재생이다.
    Result<void> Evaluate(const AnimationClipPlayback& playback) noexcept;
    Result<void> Evaluate(AnimationBlendPlayback& playback) noexcept;
    // 두 재생을 섞은 것이 결과다. weightOfFirst는 0에서 1이다.
    Result<void> Evaluate(const AnimationClipPlayback& first, const AnimationClipPlayback& second,
                          float weightOfFirst) noexcept;

    // 이 함수를 부르는 동안만 쓰는 자세 한 벌이다. 부를 때마다 같은 자리다. 오류: 할당 실패.
    Result<Span<Transform3f>> WorkPose() noexcept;

    // 입력 여럿의 속성을 섞을 때 쓴다. 이 함수를 부르는 동안만 쓰고, 부를 때마다 같은 것이다.
    AnimationAttributeBlender& AttributeBlender() noexcept;

private:
    friend class AnimationGraphUnit;
    friend class AnimationTransitionStack;

    AnimationEvaluateContext(AnimationGraphUnit& unit, const RequiredBones& required,
                             const AnimationGraphEvaluation& options, uint32 node) noexcept
        : unit_(unit), required_(required), options_(options), node_(node) {
    }

    Result<void> EvaluateTo(const AnimationClipPlayback& playback,
                            AnimationPoseBuffer& out) noexcept;
    uint32 InputNode(uint32 index) const noexcept;
    AnimationPoseBuffer* SetOutput(uint32 buffer) noexcept;

    AnimationGraphUnit& unit_;
    const RequiredBones& required_;
    const AnimationGraphEvaluation& options_;
    uint32 node_;
    bool hasOutput_ = false;
};

} // namespace rocks
