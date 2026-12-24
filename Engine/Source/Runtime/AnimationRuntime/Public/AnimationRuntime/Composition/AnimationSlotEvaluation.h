#pragma once

#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <AnimationRuntime/Composition/AnimationSlotScratch.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class PoseSkeleton;
class RequiredBones;

// 바탕 pose 위에 슬롯 하나를 쓰는 재생들을 블렌드한다(Docs/Design/AnimationComposition 7.1절, UE
// FAnimInstanceProxy::GetSlotWeight·SlotEvaluatePose).
//
// 모든 재생의 가중 합이 1을 넘으면 합으로 나눈다. 가산이 아닌 재생과 바탕(나머지 가중)을 블렌드한
// 뒤 가산 재생을 순서대로 더한다. 커브도 같은 가중을 쓴다. 가중 합이 0이면 바탕을 복사한다.
//
// 본별 블렌드 프로필을 쓰는 재생이 하나라도 있으면 본마다 가중을 따로 구한다(7.3절, UE
// SlotEvaluatePoseWithBlendProfiles). 이때 가산 재생의 가중은 나누지 않는다.
//
// 사용 예(한 슬롯 레이어):
//   if (auto done = EvaluateAnimationSlot(bones, required, playbacks.View(), extractRootMotion,
//                                         basePose.Local(), baseCurves, slotPose.Local(),
//                                         slotCurves, scratch);
//       !done) { return done; }
//
// 인자:
// - playbacks는 이 슬롯을 쓰는 재생을 시작한 순서로 담는다. 세그먼트가 없는 트랙은 이 슬롯을 쓰지
//   않는 것으로 보고 건너뛴다(UE IsValidSlot).
// - extractRootMotion이 참이면 rootMotion.enable을 켠 클립의 root를 고정한다.
// - source와 out의 길이는 bones의 본 수다. 필요 본의 평가 목록 칸만 읽고 쓴다.
//
// 오류: 할당 실패뿐이다. 실패하면 out과 outCurves의 내용은 정하지 않는다.
// 계약(ROCKS_ASSERT): 재생의 binding은 composition과 bones로 만든 것이고, track은 있는 번호이고,
// 가중은 0 이상이며 유한하다. out은 source와, outCurves는 sourceCurves와 다른 버퍼다.
// 스레드: 입력은 읽기만 하므로 scratch와 출력이 다르면 여러 worker가 동시에 불러도 된다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateAnimationSlot(const PoseSkeleton& bones, const RequiredBones& required,
                      Span<const AnimationSlotPlayback> playbacks, bool extractRootMotion,
                      Span<const Transform3f> source, const CurveSet& sourceCurves,
                      Span<Transform3f> out, CurveSet& outCurves,
                      AnimationSlotScratch& scratch) noexcept;

} // namespace rocks
