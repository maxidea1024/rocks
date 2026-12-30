#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionBoneScratch.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <MotionWarping/MotionWarpAnimation.h>

namespace rocks {

// 컴포지션 재생 하나를 계산이 읽는 애니메이션으로 보인다(Docs/Design/MotionWarping 4.2절). root
// motion처럼 첫 슬롯 트랙만 본다.
//
// 사용 예:
//   const float motionEnd = FindMotionWarpMotionEnd(data, rate, autoBlendOut);
//   const MotionWarpCompositionAnimation animation(mesh.bones, data, binding, motionEnd, scratch);
//   const Transform3f motion = WarpRootMotion({animation, ranges, component, actor}, steps, log);
//
// 인자: binding은 composition과 skeleton으로 만든 것이다. motionEnd는 FindMotionWarpMotionEnd의
// 값이다. scratch는 본을 읽을 때 쓰는 작업 버퍼다.
// 수명: 인자를 모두 가리키기만 하므로 이 객체보다 오래 살아야 한다.
// 할당: 본을 읽을 때 scratch를 키우고 본 목록을 만든다. 실패하면 본이 없는 것과 같다. 나머지는
// 할당하지 않는다. 스레드: scratch를 함께 쓰지 않으면 여러 스레드가 따로 만들어 쓸 수 있다.
class ROCKS_MOTIONWARPING_API MotionWarpCompositionAnimation final : public MotionWarpAnimation {
public:
    MotionWarpCompositionAnimation(const PoseSkeleton& skeleton,
                                   const AnimationCompositionData& composition,
                                   const AnimationCompositionBinding& binding, float motionEnd,
                                   AnimationCompositionBoneScratch& scratch) noexcept;

    Transform3f ExtractMotion(float begin, float end) const noexcept override;
    Transform3f RootTransform(float time) const noexcept override;
    Optional<Transform3f> BoneTransform(Name bone, float time) const noexcept override;

    float MotionEnd() const noexcept override {
        return motionEnd_;
    }

private:
    const PoseSkeleton& skeleton_;
    const AnimationCompositionData& composition_;
    const AnimationCompositionBinding& binding_;
    float motionEnd_ = 0.0f;
    AnimationCompositionBoneScratch& scratch_;
};

} // namespace rocks
