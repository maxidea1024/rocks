#pragma once

#include <AnimationRuntime/ClipPoseContext.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

// 클립 pose 평가의 내부 방식이다(Docs/Design/AnimationRuntime 5.2절·7.6.3절).
namespace rocks {

class ClipBinding;
class PoseSkeleton;
class RequiredBones;
struct ClipPlayback;

namespace animation_runtime_detail {

enum class ClipEvaluationMode : uint8 {
    // 재생 평가(EvaluateClipPose): 메시 기준 local, 리타깃, root motion 고정.
    Playback,
    // additive bake와 같은 평가(UE 쿠킹이 스켈레톤 bone container에서 additive를 만드는 경로):
    // 스켈레톤 기준 local(PoseSkeleton::SkeletonReferenceLocal), 리타깃 없음, root 고정은
    // forceRootLock만(root motion을 뽑지 않는 평가).
    AdditiveBake
};

void EvaluateClipPoseWithMode(const PoseSkeleton& bones, const ClipBinding& binding,
                              const ClipPlayback& playback, const RequiredBones& required,
                              const ClipPoseContext& context, ClipEvaluationMode mode,
                              Span<Transform3f> local, Span<Transform3f> component) noexcept;

} // namespace animation_runtime_detail

} // namespace rocks
