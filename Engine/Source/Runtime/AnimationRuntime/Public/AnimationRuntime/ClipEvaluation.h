#pragma once

#include <AnimationRuntime/ClipPoseContext.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>

namespace rocks {

class ClipBinding;
class PoseSkeleton;
class RequiredBones;
struct ClipPlayback;

// 쿠킹 클립의 시간 context.seconds pose를 local에 쓴다(Docs/Design/AnimationRuntime 5.2절, UE
// UAnimSequence::GetBonePose non-additive·DecompressPose).
//
// 차례: 평가 목록 칸을 기준 local로 → 평가 목록 본의 트랙 표본(Skeleton 방식은 이동을 쓰지 않음) →
// 트랙 본 리타깃(AnimationScaled·AnimationRelative·OrientAndScale) → root 고정((extractRootMotion
// && rootMotion.enable) || forceRootLock — RefPose·FirstFrame·Zero) → 평가 목록의 가상 본(평가된
// 원본·대상 component로, 대상이 평가 목록에 없으면 기준 local). 평가 목록 밖 칸은 건드리지
// 않는다(칸 계약 — 3.5절).
//
// 인자: binding은 bones·playback으로 만든 것이고 required는 bones의 필요 본이다. component는 작업
// 버퍼다 — 가상 본이 평가 목록에 있으면 평가 목록의 원본 본과 가상 본 칸에 이 pose의 component
// 변환이 남고, 나머지 칸은 정하지 않는다.
//
// 사용 예:
//   ClipPoseContext context;
//   context.seconds = time;
//   context.interpolation = clip.interpolation;
//   context.rootMotion = clip.rootMotion;
//   EvaluateClipPose(bones, binding, playback, required, context, pose.Local(), scratch.View());
//
// 계약: local·component 길이는 bones.BoneCount()이고 binding.BoneCount()와 같다(ROCKS_ASSERT).
// 할당하지 않는다. 스레드: 입력은 읽기만 하므로 여러 worker가 같은 입력을 동시에 써도 된다.
ROCKS_ANIMATIONRUNTIME_API void
EvaluateClipPose(const PoseSkeleton& bones, const ClipBinding& binding,
                 const ClipPlayback& playback, const RequiredBones& required,
                 const ClipPoseContext& context, Span<Transform3f> local,
                 Span<Transform3f> component) noexcept;

// 쿠킹 클립 커브의 시간 seconds 값을 values에 쓴다(Docs/Design/AnimationRuntime 5.3절, UE float
// 커브 평가). values[i]는 playback.curves[i]의 값이고 이름은 playback.curves[i].name이다. 표시
// (editable·metadata·disabled)와 상관없이 모두 평가한다(UE와 같다).
//
// 계약: values 길이는 playback.curves.Size()다(ROCKS_ASSERT). 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API void EvaluateClipCurves(const ClipPlayback& playback, double seconds,
                                                   Span<float> values) noexcept;

} // namespace rocks
