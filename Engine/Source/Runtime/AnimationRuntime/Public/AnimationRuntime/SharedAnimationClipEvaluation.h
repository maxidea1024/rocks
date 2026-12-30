#pragma once

#include <AnimationRuntime/ClipTravel.h>
#include <AnimationRuntime/SharedAnimationClip.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

// 공용 클립 하나의 평가다. 컴포지션, 애니메이션 블렌드, 애니메이션 그래프가 함께 쓴다. 가산 클립은
// 차이값을 낸다. 기준 클립이 없는 가산 클립은 차이 없음이고, 알리는 일은 재생하는 쪽이 한 번 한다.
//
// 공통 계약(ROCKS_ASSERT): bindings는 clips로 만든 것이다(BindSharedAnimationClips). clip은 clips의
// 번호다. 스레드: 입력은 읽기만 한다.
namespace rocks {

class ClipBinding;
class CurveSet;
class PoseSkeleton;
class RequiredBones;

// seconds의 pose를 out에 쓴다. required의 평가 목록 칸만 쓴다. extractRootMotion은 root motion을 켠
// 클립의 root를 고정할지다. component와 baseLocal은 작업 버퍼이고 내용은 정하지 않는다. 할당하지
// 않는다.
//
// 사용 예:
//   EvaluateSharedAnimationClip(bones, required, data.clips.View(), bindings.View(), clip, seconds,
//                               false, pose, component.View(), baseLocal.View());
//
// 계약(ROCKS_ASSERT): 버퍼 셋의 길이는 본 수다.
ROCKS_ANIMATIONRUNTIME_API void EvaluateSharedAnimationClip(
    const PoseSkeleton& bones, const RequiredBones& required, Span<const SharedAnimationClip> clips,
    Span<const ClipBinding> bindings, uint32 clip, double seconds, bool extractRootMotion,
    Span<Transform3f> out, Span<Transform3f> component, Span<Transform3f> baseLocal) noexcept;

// seconds의 커브를 out에 쓴다. baseScratch는 작업 묶음이고 out과 다른 객체다.
// 오류: 할당 실패. 그때 out의 내용은 정하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateSharedAnimationClipCurves(Span<const SharedAnimationClip> clips,
                                  Span<const ClipBinding> bindings, uint32 clip, double seconds,
                                  CurveSet& out, CurveSet& baseScratch) noexcept;

// travel만큼 지나간 동안의 root 이동(component 공간)이다. 클립이 root motion을 켰는지는 보지
// 않는다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Transform3f ExtractSharedAnimationClipRootMotion(
    Span<const SharedAnimationClip> clips, Span<const ClipBinding> bindings, uint32 clip,
    const ClipTravel& travel) noexcept;

} // namespace rocks
