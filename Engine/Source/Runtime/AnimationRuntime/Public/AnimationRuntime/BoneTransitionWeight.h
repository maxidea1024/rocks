#pragma once

#include <AnimationRuntime/BoneTransitionProgress.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 본별 블렌드 프로필로 pose 사이의 전환을 섞을 때의 가중이다(Docs/Design/AnimationGraph 17.3절, UE
// UBlendProfile::CalculateBoneWeight). 할당하지 않고 여러 스레드가 동시에 불러도 된다.
namespace rocks {

struct PoseBlendProfile;

// TimeFactor 배율이 scale인 본에서 진행한 비율(0–1)이다. 배율이 0.5면 전체 시간의 반에 끝난다. 1
// 이상이면 전체와 같고, 0이면 처음부터 1이다.
ROCKS_ANIMATIONRUNTIME_API float EvaluateBoneBlendEasing(const BoneTransitionProgress& progress,
                                                         float scale) noexcept;

// WeightFactor 배율이 scale인 본에서, 들어오는 pose와 나가는 pose의 가중이다. weight는 전체
// 가중이다. 0이 되지 않고, 합이 1이 아니다. 함께 섞는 pose의 합으로 나누어 쓴다.
ROCKS_ANIMATIONRUNTIME_API float ScaleIncomingBoneWeight(float weight, float scale) noexcept;
ROCKS_ANIMATIONRUNTIME_API float ScaleOutgoingBoneWeight(float weight, float scale) noexcept;

// 두 pose를 잇는 전환에서 목적 pose의 본마다의 비율(0–1)을 out에 쓴다. BlendTwoPosesPerBone의
// weightsOfSecond로 쓴다. out의 길이는 본 수다(ROCKS_ASSERT). bones의 칸만 쓴다.
//
// 사용 예:
//   EvaluateBoneTransitionWeights(profile, progress, required.Evaluate(), weights);
//   BlendTwoPosesPerBone(from, to, weights, required.Evaluate(), out);
ROCKS_ANIMATIONRUNTIME_API void
EvaluateBoneTransitionWeights(const PoseBlendProfile& profile,
                              const BoneTransitionProgress& progress, Span<const uint16> bones,
                              Span<float> out) noexcept;

} // namespace rocks
