#pragma once

#include <AnimationGraph/AnimationBlendPlayStep.h>
#include <AnimationGraph/AnimationBlendSampleStep.h>
#include <AnimationGraph/AnimationClipPlayStep.h>
#include <AnimationGraph/AnimationClipSampleStep.h>
#include <AnimationGraph/AnimationPoseUpdate.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <Base/Types.h>
#include <Core/Math/RandomStream.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks {

class AnimationBlendPlayback;
class AnimationClipPlayback;
class AnimationCompositionPlayer;
class AnimationGraphBinding;
class AnimationGraphUnit;
class AnimationStateMachineContext;
struct AnimationInertialRequest;

// pose 노드가 갱신할 때 받는 문맥이다(Docs/Design/AnimationGraph 14.5·14.6절).
class ROCKS_ANIMATIONGRAPH_API AnimationUpdateContext {
public:
    double DeltaSeconds() const noexcept;

    // 지금의 월드 시간(초)이다(AnimationGraphStep::worldSeconds). World가 멈추면 함께 멈춘다.
    double WorldSeconds() const noexcept;

    // 앞 갱신에 쓰이지 않다가 다시 쓰이는지다. 처음 갱신도 참이다.
    bool IsRestarted() const noexcept;

    // 이 노드가 결과에서 차지하는 비율, root motion의 비율, 밀려나는 가지인지다.
    float Weight() const noexcept;
    float RootMotionWeight() const noexcept;
    bool IsInactive() const noexcept;

    // 이번 갱신의 LOD 번호다(AnimationGraphStep::lod).
    int32 Lod() const noexcept;

    // 값 입력이다. index는 값 핀만 센 번호다.
    AnimationValueSlot Value(uint32 index) const noexcept;

    // 마지막으로 평가한 결과의 애니메이션 커브다. 없는 이름이면 0이다.
    float PoseCurve(Name name) const noexcept;

    // 유한하지 않은 계산을 정해 둔 값으로 바꿨다고 알린다(AnimationValueContext::ReportInvalid).
    void ReportInvalid() noexcept;

    // 이 노드의 새 난수열이다. 부를 때마다 처음부터이므로 노드의 상태에 한 번 담아 두고 쓴다.
    // 캐릭터와 노드마다 다르고, 인스턴스의 시드가 같으면 같다.
    RandomStream MakeRandomStream() const noexcept;

    // pose 입력의 수다.
    uint32 PoseCount() const noexcept;

    const AnimationGraphBinding& Binding() const noexcept;

    // 컴포넌트의 컴포지션이다. 갱신하는 동안만 읽는다. 없으면 nullptr이다.
    const AnimationCompositionPlayer* Compositions() const noexcept;

    // 이 노드가 slot을 보인다고 알린다. 재생이 없어도 부른다. 그 슬롯의 root motion을 이 노드의
    // 비율로 더하게 된다(AnimationGraphInstance::SlotShares). 오류: 할당 실패.
    Result<void> ShareSlot(Name slot) noexcept;

    // 이 노드의 자세가 이번에 바로 바뀌므로 관성으로 이어 달라고 부탁한다. 뿌리 쪽으로 가장 가까운
    // 관성 노드가 받고, 없으면 컴포넌트가 받는다(AnimationGraphInstance::InertialRequests).
    // 평가하지 않는 노드의 요청은 버린다. 오류: 할당 실패. 계약(ROCKS_ASSERT): 시간은 0 이상이고
    // 유한하다.
    //
    // 사용 예(동작을 바꾸는 노드의 Update):
    //   AnimationInertialRequest request;
    //   request.seconds = 0.2f;
    //   if (auto asked = context.RequestInertialBlend(request); !asked) { return asked; }
    Result<void> RequestInertialBlend(const AnimationInertialRequest& request) noexcept;

    // 이 노드에 컴포지션이 부탁한 관성이 남아 있다고 알린다(HasCompositionInertia).
    void ReportCompositionInertia() noexcept;

    // pose 입력 index를 갱신하게 한다. weight는 이 노드의 가중 가운데 입력에 줄 비율이다. 부르지
    // 않은 입력은 이번에 갱신되지 않는다. index는 pose 핀만 센 번호다.
    //
    // 계약(ROCKS_ASSERT): 한 갱신에 한 입력을 한 번만 부른다. 비율은 0 이상이고 유한하다.
    void UpdatePose(uint32 index, float weight, const AnimationPoseUpdate& options = {}) noexcept;

    // pose 입력 index와 그 아래를 처음 상태로 되돌리게 한다. 그 입력이 다음에 갱신될 때 되돌린다.
    // 이번에 갱신하면 이번에 되돌린다.
    void ResetPose(uint32 index) noexcept;

    // 편집기가 이번 갱신에 playback을 옮기는 자리(초)다. 옮기지 않으면 비어 있다. 클립의 범위를
    // 넘을 수 있다. playback의 시간으로 앞일을 정하는 노드가 본다: 재생을 시작하기 전에는 옛
    // 자리가 남아 있다.
    Optional<double> MovedSeconds(const AnimationClipPlayback& playback) const noexcept;

    // 재생이나 표본을 진행하게 한다. 그래프를 다 갱신한 뒤에 진행하므로, 부른 뒤에도 playback의
    // 시간은 아직 그대로다. 이벤트와 root motion은 이 노드의 가중으로 나온다.
    //
    // 오류: 할당 실패. 계약(ROCKS_ASSERT): 한 갱신에 재생 하나를 한 번만 부른다. Play를 부르는
    // 노드의 클래스에는 CountsForRemainingTime이 있다(AnimationPoseFunctionsOf). 없으면 상태 기계의
    // 자동 전이가 이 재생을 조용히 빠뜨린다.
    Result<void> Play(AnimationClipPlayback& playback, const AnimationClipPlayStep& step) noexcept;
    Result<void> Play(AnimationBlendPlayback& playback,
                      const AnimationBlendPlayStep& step) noexcept;
    Result<void> Sample(AnimationClipPlayback& playback,
                        const AnimationClipSampleStep& step) noexcept;
    Result<void> Sample(AnimationBlendPlayback& playback,
                        const AnimationBlendSampleStep& step) noexcept;

private:
    friend class AnimationGraphUnit;
    friend class AnimationStateMachineContext;

    AnimationUpdateContext(AnimationGraphUnit& unit, uint32 node) noexcept
        : unit_(unit), node_(node) {
    }

    // 노드가 남은 시간에 셀지를 정했는지다.
    bool StatesRemainingTime() const noexcept;

    // 재생에 이번 갱신의 일을 적기 시작한다.
    template <typename T>
    void BeginRequest(T& playback) noexcept;

    AnimationGraphUnit& unit_;
    uint32 node_;
};

} // namespace rocks
