#pragma once

#include <AnimationRuntime/Blend/AnimationBlendScratch.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class AnimationAttributeBlendModeTable;
class AnimationAttributeSet;
class AnimationBlendPlayer;
class ClipBinding;
class CurveSet;
class PoseSkeleton;
class RequiredBones;
struct AnimationBlendData;

// player의 지금 자세를 out에 쓴다(UE UBlendSpace::GetAnimationPose — Docs/Design/AnimationBlend
// 6.5절). 표본마다 클립을 평가해 가중으로 섞는다. 표본이 하나면 클립 하나를 평가한 것과 같다.
// 본별 속도가 있으면 본마다 자기 가중으로 섞고, data.meshSpaceBoneBlend면 회전을 메시 공간에서
// 섞는다. data.additiveType이 None이 아니면 결과는 차이값이므로 AccumulateAdditive로 바탕에 더한다.
//
// 사용 예:
//   if (auto ready = scratch.Prepare(data, bones); !ready) { return ready; }  // 한 번
//   EvaluateAnimationBlend(bones, required, data, bindings.View(), player, false, pose, scratch);
//
// 인자: bindings는 data.clips로 만든 것이다(BindSharedAnimationClips). extractRootMotion은 root
// motion을 켠 클립의 root를 고정할지다(ClipPoseContext::extractRootMotion).
// 결과: required의 평가 목록 칸만 쓴다. 가산의 기준 클립이 없는 표본은 차이 없음이다.
// 계약(ROCKS_ASSERT): player는 data로 한 번 이상 진행했다. out의 길이는 본 수이고 scratch는 같은
// data와 bones로 준비했다. 할당하지 않는다. 스레드: player와 data는 읽기만 한다.
ROCKS_ANIMATIONRUNTIME_API void
EvaluateAnimationBlend(const PoseSkeleton& bones, const RequiredBones& required,
                       const AnimationBlendData& data, Span<const ClipBinding> bindings,
                       const AnimationBlendPlayer& player, bool extractRootMotion,
                       Span<Transform3f> out, AnimationBlendScratch& scratch) noexcept;

// player의 지금 커브를 out에 쓴다. 표본의 커브를 전체 가중으로 섞고, 어느 표본에 없는 이름은 그
// 표본의 값을 0으로 본다. 가산 블렌드면 차이값이다.
//
// 오류: 할당 실패. 그때 out의 내용은 정하지 않는다. scratch를 준비했고 out에 자리가 있으면 할당하지
// 않는다. 계약(ROCKS_ASSERT): 위와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateAnimationBlendCurves(const AnimationBlendData& data, Span<const ClipBinding> bindings,
                             const AnimationBlendPlayer& player, CurveSet& out,
                             AnimationBlendScratch& scratch) noexcept;

// player의 지금 애니메이션 속성을 out에 쓴다(Docs/Design/AnimationRuntime 10.3절). 본별 속도가
// 있으면 그 본의 자세와 같은 가중으로 섞는다. required의 평가 목록에 있는 본의 속성만 나온다.
// modes는 섞는 방식이고 nullptr이면 모두 Blend다. 가산 블렌드면 차이값이다.
//
// 오류: 할당 실패. 그때 out의 내용은 정하지 않는다. scratch와 out의 자리가 모자랄 때만 할당한다.
// 계약(ROCKS_ASSERT): 위와 같다.
ROCKS_ANIMATIONRUNTIME_API Result<void> EvaluateAnimationBlendAttributes(
    const RequiredBones& required, const AnimationBlendData& data, Span<const ClipBinding> bindings,
    const AnimationBlendPlayer& player, const AnimationAttributeBlendModeTable* modes,
    AnimationAttributeSet& out, AnimationBlendScratch& scratch) noexcept;

} // namespace rocks
