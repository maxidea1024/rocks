#pragma once

#include <AnimationRuntime/AdditiveClipInput.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class ClipBinding;
class CurveSet;
class PoseSkeleton;
class RequiredBones;
struct ClipPlayback;

// additive 입력이 평가할 수 있는 것인지다(Docs/Design/AnimationRuntime 7.6.1절, UE
// UAnimSequence::IsValidAdditive). type None이나 basePose None이면 거짓이다. 그 밖에는 Scaled는
// 기준 클립이 있으면, Frame은 기준 클립이 있고 basePoseFrame ≥ 0이면, LocalFrame은 basePoseFrame ≥
// 0이면, RefPose는 언제나 참이다.
ROCKS_ANIMATIONRUNTIME_API bool IsValidAdditive(const AdditiveClipInput& input) noexcept;

// additive 클립의 시간 context.seconds pose를 additive(차이값)로 local에 쓴다(7.6.3절, UE
// GetBonePose_Additive·GetBonePose_AdditiveMeshRotationOnly raw 경로).
//
// 차례: 대상 pose를 EvaluateClipPose로 local에 → 기준 pose(RefPose는 메시 기준 local,
// Scaled·Frame은 기준 클립, LocalFrame은 이 클립을 기준 시간(7.6.2절)에 평가)를 baseLocal에 →
// MeshSpaceRotation이면 둘을 mesh 회전으로 → ConvertToAdditive. 결과는 AccumulateAdditive(7.4절)에
// 같은 type으로 넘긴다.
//
// 결과: 유효하면 참이다. 유효하지 않으면(IsValidAdditive 거짓 — 기준 클립이 로드되지 않은 경우 등)
// 평가 목록 칸을 additive 항등(회전 항등·이동 0·scale 0 — UE ResetToAdditiveIdentity)으로 쓰고
// 거짓이다. 데이터 오류이므로 부르는 쪽이 한 번 기록한다.
//
// 사용 예:
//   if (!EvaluateAdditiveClipPose(bones, binding, playback, required, context, input,
//                                 additive.Local(), scratch.View(), baseScratch.View())) {
//       LogInvalidAdditiveOnce(clip);
//   }
//   AccumulateAdditive(bones, pose.Local(), additive.Local(), weight, input.type,
//                      required.Evaluate());
//
// 인자: component는 두 평가가 함께 쓰는 작업 버퍼이고 내용은 정하지 않는다. baseLocal은 작업
// 버퍼다(평가 목록 칸에 기준 pose가 남는다). 평가 목록 밖 칸은 local에서 건드리지 않는다.
// 계약: input.type은 None이 아니다. 버퍼 길이는 bones.BoneCount()이고 기준 클립 연결도 bones로
// 만든 것이다(ROCKS_ASSERT). 할당하지 않는다. 스레드: 입력은 읽기만 한다.
ROCKS_ANIMATIONRUNTIME_API bool EvaluateAdditiveClipPose(
    const PoseSkeleton& bones, const ClipBinding& binding, const ClipPlayback& playback,
    const RequiredBones& required, const ClipPoseContext& context, const AdditiveClipInput& input,
    Span<Transform3f> local, Span<Transform3f> component, Span<Transform3f> baseLocal) noexcept;

// additive 클립의 시간 seconds 커브를 차이값으로 out에 쓴다(7.7.4절, UE GetBonePose_Additive의
// OutCurve.ConvertToAdditive(BaseCurve) — bake 결과). 기준 커브는 Scaled·Frame이면 기준 클립,
// LocalFrame이면 이 클립의 기준 시간 커브이고, RefPose면 비어 있다(대상 값 그대로).
//
// 결과: 유효하지 않으면(IsValidAdditive 거짓) out을 비우고 성공이다. 할당 실패면 그 오류이고 out
// 내용은 정하지 않는다. baseScratch는 작업 묶음이다(기준 커브가 남는다).
// 계약: input.type은 None이 아니고 out과 baseScratch는 다른 객체다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API Result<void> EvaluateAdditiveClipCurves(const ClipPlayback& playback,
                                                                   double seconds,
                                                                   const AdditiveClipInput& input,
                                                                   CurveSet& out,
                                                                   CurveSet& baseScratch) noexcept;

} // namespace rocks
