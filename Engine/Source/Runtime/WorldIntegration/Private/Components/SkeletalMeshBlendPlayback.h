#pragma once

#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/Blend/AnimationBlendScratch.h>
#include <AnimationRuntime/ClipBinding.h>
#include <AnimationRuntime/SharedAnimationClipWarning.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>

namespace rocks {

class AnimationAttributeBlendModeTable;
class AnimationAttributeSet;
class CurveSet;
class PoseSkeleton;
class RequiredBones;

// SkeletalMeshComponent 하나가 애니메이션 블렌드 하나를 재생하는 상태다(Docs/Design/AnimationBlend
// 6.6절). 컴포넌트가 블렌드를 처음 재생할 때 만들고 컴포넌트와 함께 없앤다. 이벤트 처리기가 에셋을
// 바꾸는 동안에도 이 객체는 남는다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: World의 게임 스레드에서만 쓴다.
class SkeletalMeshBlendPlayback {
public:
    explicit SkeletalMeshBlendPlayback(Allocator& allocator) noexcept
        : player_(allocator), bindings_(allocator), scratch_(allocator), difference_(allocator),
          advanced_(allocator) {
    }

    // data를 재생할 자리를 잡는다. 이어서 Restart를 부른다. 오류: 할당 실패. 그때 앞 자료는
    // 그대로다.
    Result<void> SetData(SharedPtr<const AnimationBlendShared> data) noexcept;
    // 자료와 본 연결을 놓는다.
    void Release() noexcept;

    // 로드한 자료다. 없으면 비어 있다.
    const SharedPtr<const AnimationBlendShared>& Data() const noexcept {
        return data_;
    }

    // 처음 상태로 되돌려 position에서 시작한다. 시간 0만큼 한 번 진행하므로 바로 평가할 수 있다.
    // 아직 내지 않은 이벤트가 쓰는 AdvancedSamples는 그대로다.
    // 계약(ROCKS_ASSERT): 자료가 있다.
    void Restart(Vec2 input, double position, bool loop) noexcept;

    // 다음 진행의 입력이다. 아직 시간이 흐르지 않았으면 이 입력에서 다시 시작한다.
    void SetInput(Vec2 input, bool loop) noexcept;

    // 시간을 진행한다. 계약(ROCKS_ASSERT): AnimationBlendPlayer::Advance와 같다.
    void Advance(double deltaSeconds, float playRate, bool loop) noexcept;
    void SetPosition(double position) noexcept;

    double Position() const noexcept {
        return player_.Position();
    }

    Vec2 SmoothedInput() const noexcept;

    // AnimationBlendPlayer::Length와 PositionLoops다. 계약(ROCKS_ASSERT): 자료가 있다.
    double Length() const noexcept;

    int32 AdvancedLoops() const noexcept {
        return player_.PositionLoops();
    }

    // 자료가 있고 가산 블렌드인지다.
    bool IsAdditive() const noexcept;

    // 지금 표본이다. SetPosition 뒤에는 옮긴 구간이다. 이 객체를 바꿀 때까지 유효하다.
    Span<const AnimationBlendSamplePlayback> Samples() const noexcept {
        return player_.Samples();
    }

    // 마지막 Advance의 표본이다. 그 뒤에 SetPosition이나 Restart를 불러도 그대로다.
    Span<const AnimationBlendSamplePlayback> AdvancedSamples() const noexcept {
        return advanced_.View();
    }

    // 자료의 클립을 메시의 본과 연결하고 평가할 자리를 잡는다. 오류: BindSharedAnimationClips의
    // 오류, 할당 실패. 그때 평가하지 않는다.
    Result<void> Bind(const PoseSkeleton& bones,
                      Array<SharedAnimationClipWarning>& warnings) noexcept;

    // 커브의 이름이 가장 많을 때의 수다. 평가 결과를 받을 CurveSet의 자리를 잡는 데 쓴다.
    uint32 CurveCapacity() const noexcept;

    // 지금 자세를 local의 required 평가 목록 칸에 쓴다. 가산 블렌드는 참조 pose에 더한다.
    // 계약(ROCKS_ASSERT): bones로 Bind했다. 할당하지 않는다.
    void EvaluatePose(const PoseSkeleton& bones, const RequiredBones& required,
                      bool extractRootMotion, Span<Transform3f> local) noexcept;
    // 가산 블렌드의 차이값을 local의 자세에 더한다. 나머지는 EvaluatePose와 같다.
    // 계약(ROCKS_ASSERT): 가산 블렌드다.
    void AddPose(const PoseSkeleton& bones, const RequiredBones& required, bool extractRootMotion,
                 Span<Transform3f> local) noexcept;
    // 지금 커브를 out에 쓴다. 오류와 계약은 EvaluateAnimationBlendCurves와 같다.
    Result<void> EvaluateCurves(CurveSet& out) noexcept;
    // 지금 애니메이션 속성을 out에 쓴다. 나머지는 EvaluateAnimationBlendAttributes와 같다.
    Result<void> EvaluateAttributes(const RequiredBones& required,
                                    const AnimationAttributeBlendModeTable* modes,
                                    AnimationAttributeSet& out) noexcept;

    // AdvancedSamples의 움직임(component 공간)이다. 없으면 비어 있다. 계약: Bind했다.
    Optional<Transform3f> RootMotion() const noexcept;

private:
    // 재생기를 지금 입력으로 한 번 진행한다.
    void Step(double deltaSeconds, float playRate, bool loop) noexcept;

    SharedPtr<const AnimationBlendShared> data_;
    AnimationBlendPlayer player_;
    Array<ClipBinding> bindings_;
    AnimationBlendScratch scratch_;
    // 가산 블렌드의 차이값이다. 가산이 아니면 비어 있다.
    Array<Transform3f> difference_;
    // 표본 수만큼 자리를 잡는다.
    Array<AnimationBlendSamplePlayback> advanced_;
    Vec2 input_;
    // 시작한 뒤 시간이 흘렀는지다.
    bool hasAdvanced_ = false;
};

} // namespace rocks
