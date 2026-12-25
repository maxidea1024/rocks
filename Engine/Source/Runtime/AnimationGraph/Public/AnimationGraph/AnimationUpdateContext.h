#pragma once

#include <AnimationGraph/AnimationBlendPlayStep.h>
#include <AnimationGraph/AnimationBlendSampleStep.h>
#include <AnimationGraph/AnimationClipPlayStep.h>
#include <AnimationGraph/AnimationClipSampleStep.h>
#include <AnimationGraph/AnimationPoseUpdate.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationBlendPlayback;
class AnimationClipPlayback;
class AnimationCompositionPlayer;
class AnimationGraphBinding;
class AnimationGraphInstance;

// pose 노드가 갱신할 때 받는 문맥이다(Docs/Design/AnimationGraph 14.5·14.6절).
class ROCKS_ANIMATIONGRAPH_API AnimationUpdateContext {
public:
    double DeltaSeconds() const noexcept;

    // 앞 갱신에 쓰이지 않다가 다시 쓰이는지다. 처음 갱신도 참이다.
    bool IsRestarted() const noexcept;

    // 이 노드가 결과에서 차지하는 비율, root motion의 비율, 밀려나는 가지인지다.
    float Weight() const noexcept;
    float RootMotionWeight() const noexcept;
    bool IsInactive() const noexcept;

    // 값 입력이다. index는 값 핀만 센 번호다.
    AnimationValueSlot Value(uint32 index) const noexcept;

    // 마지막으로 평가한 결과의 애니메이션 커브다. 없는 이름이면 0이다.
    float PoseCurve(Name name) const noexcept;

    // 유한하지 않은 계산을 정해 둔 값으로 바꿨다고 알린다(AnimationValueContext::ReportInvalid).
    void ReportInvalid() noexcept;

    // pose 입력의 수다.
    uint32 PoseCount() const noexcept;

    const AnimationGraphBinding& Binding() const noexcept;

    // 컴포넌트의 컴포지션이다. 갱신하는 동안만 읽는다. 없으면 nullptr이다.
    const AnimationCompositionPlayer* Compositions() const noexcept;

    // 이 노드가 slot의 컴포지션을 보인다고 알린다. 그 컴포지션의 root motion을 이 노드의 비율로
    // 더하게 된다(AnimationGraphInstance::SlotShares). 오류: 할당 실패.
    Result<void> ShareSlot(Name slot) noexcept;

    // pose 입력 index를 갱신하게 한다. weight는 이 노드의 가중 가운데 입력에 줄 비율이다. 부르지
    // 않은 입력은 이번에 갱신되지 않는다. index는 pose 핀만 센 번호다.
    //
    // 계약(ROCKS_ASSERT): 한 갱신에 한 입력을 한 번만 부른다. 비율은 0 이상이고 유한하다.
    void UpdatePose(uint32 index, float weight, const AnimationPoseUpdate& options = {}) noexcept;

    // pose 입력 index와 그 아래를 처음 상태로 되돌리게 한다. 그 입력이 다음에 갱신될 때 되돌린다.
    // 이번에 갱신하면 이번에 되돌린다.
    void ResetPose(uint32 index) noexcept;

    // 재생이나 표본을 진행하게 한다. 그래프를 다 갱신한 뒤에 진행하므로, 부른 뒤에도 playback의
    // 시간은 아직 그대로다. 이벤트와 root motion은 이 노드의 가중으로 나온다.
    //
    // 오류: 할당 실패. 계약(ROCKS_ASSERT): 한 갱신에 재생 하나를 한 번만 부른다.
    Result<void> Play(AnimationClipPlayback& playback, const AnimationClipPlayStep& step) noexcept;
    Result<void> Play(AnimationBlendPlayback& playback,
                      const AnimationBlendPlayStep& step) noexcept;
    Result<void> Sample(AnimationClipPlayback& playback,
                        const AnimationClipSampleStep& step) noexcept;
    Result<void> Sample(AnimationBlendPlayback& playback,
                        const AnimationBlendSampleStep& step) noexcept;

private:
    friend class AnimationGraphInstance;

    AnimationUpdateContext(AnimationGraphInstance& instance, uint32 node) noexcept
        : instance_(instance), node_(node) {
    }

    AnimationGraphInstance& instance_;
    uint32 node_;
};

} // namespace rocks
