#pragma once

#include <AnimationRuntime/Composition/AnimationSlotOptions.h>
#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <AnimationRuntime/Composition/AnimationSlotScratch.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class PoseChannels;
class PoseSkeleton;
class RequiredBones;

// 바탕 pose 위에 슬롯 하나를 쓰는 재생들을 블렌드한다(Docs/Design/AnimationComposition 7.1절, UE
// FAnimInstanceProxy::GetSlotWeight·SlotEvaluatePose).
//
// 모든 재생의 가중 합이 1을 넘으면 합으로 나눈다. 가산이 아닌 재생과 바탕(나머지 가중)을 블렌드한
// 뒤 가산 재생을 순서대로 더한다. 커브와 속성도 같은 가중을 쓴다. 가중 합이 0이면 바탕을 복사한다.
//
// 본별 블렌드 프로필을 쓰는 재생이 하나라도 있으면 본마다 가중을 따로 구한다(7.3절, UE
// SlotEvaluatePoseWithBlendProfiles). 속성도 그 본의 가중을 쓰고, 커브는 재생의 전체 가중을 쓴다.
// 이때 가산 재생의 가중은 나누지 않는다.
//
// 사용 예(한 슬롯 레이어):
//   if (auto done = EvaluateAnimationSlot(bones, required, playbacks.View(), options,
//                                         basePose.Local(), baseChannels, slotPose.Local(),
//                                         slotChannels, scratch);
//       !done) { return done; }
//
// 인자:
// - playbacks는 이 슬롯을 쓰는 재생을 시작한 순서로 담는다. 세그먼트가 없는 트랙은 이 슬롯을 쓰지
//   않는 것으로 보고 건너뛴다(UE IsValidSlot).
// - source와 out의 길이는 bones의 본 수다. 필요 본의 평가 목록 칸만 읽고 쓴다. 평가 목록에 없는
// 본의
//   속성은 바탕의 것을 그대로 옮긴다.
//
// 오류: 할당 실패뿐이다. 실패하면 out과 outChannels의 내용은 정하지 않는다.
// 계약(ROCKS_ASSERT): 재생의 binding은 composition과 bones로 만든 것이고, track은 있는 번호이고,
// 가중은 0 이상이며 유한하다. out은 source와, outChannels는 sourceChannels와 다른 버퍼다.
// 스레드: 입력은 읽기만 하므로 scratch와 출력이 다르면 여러 worker가 동시에 불러도 된다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
EvaluateAnimationSlot(const PoseSkeleton& bones, const RequiredBones& required,
                      Span<const AnimationSlotPlayback> playbacks,
                      const AnimationSlotOptions& options, Span<const Transform3f> source,
                      const PoseChannels& sourceChannels, Span<Transform3f> out,
                      PoseChannels& outChannels, AnimationSlotScratch& scratch) noexcept;

} // namespace rocks
