#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetargetTools/RetargetAlignInput.h>
#include <PoseRetargetTools/RetargetAlignIssue.h>
#include <PoseRetargetTools/RetargetAlignMethod.h>

// 리타깃 pose를 저절로 맞추는 계산이다(Docs/Design/PoseRetarget 7.4절 — UE
// FRetargetAutoPoseGenerator). 에셋을 고치지 않고 새 값을 준다. 적는 일은 부르는 쪽이 한다. 원본의
// 크기 설정을 곱하지 않은 메시 공간에서 잰다. 상태가 없어 어느 스레드에서 불러도 된다.
//
//   RetargetAlignInput input;
//   input.align = {.skeleton = &binding->Target(), .referenceLocal = targetPose, .pose = pose};
//   input.match = {.skeleton = &binding->Source(), .referenceLocal = sourcePose, .pose = other};
//   input.pairs = binding->ChainPairs();
//   auto aligned = AlignRetargetPose(input, RetargetAlignMethod::Direction, {}, names, issues,
//                                    allocator);
//   if (aligned) { *pose = Move(aligned.Value()); }
namespace rocks {

class NamePool;

// 골반이 이보다 낮으면 크기의 비율을 구할 수 없어 대상이 멀리 날아간다(cm).
inline constexpr double LowestRetargetPelvis = 1.0;

// bones를 상대에 맞춘 pose다. 뿌리에서 끝의 차례로 맞추므로 앞 본을 돌린 결과가 뒤 본에 쓰인다.
//   - bones가 비면 먼저 pose를 비우고(골반의 이동도) 짝지은 모든 본과 골반을 맞춘다.
//   - 비지 않으면 그 본만 바꾼다. 다른 본의 줄은 값이 그대로다.
// 골반은 어느 방식이든 척추 사슬의 방향으로 맞춘다. 척추는 사슬의 이름(names에서 읽는다)으로
// 찾는다. 이름은 align의 pose의 것이다. 건너뛴 본은
// issues 끝에 더한다. 짝이 없는 본과 사슬의 끝 본은 bones에 있을 때만 적는다. Mesh 방식에서 어느
// 쪽이든 정점이 없으면 까닭을 적고 pose를 그대로 준다. 오류: InvalidArgument(뼈대가 없거나 기준
// pose의 본 수가 다름), OutOfMemory.
ROCKS_POSERETARGETTOOLS_API Result<RetargetPose>
AlignRetargetPose(const RetargetAlignInput& input, RetargetAlignMethod method,
                  Span<const Name> bones, NamePool& names, Array<RetargetAlignIssue>& issues,
                  Allocator& allocator) noexcept;

// bone이 메시의 기준 pose에서 가진 높이로 돌아오도록 위아래로 옮긴 골반의 이동이다
// (RetargetPose::pelvisOffset). 있던 이동에 더한다. bone이 비면 짝지은 본 가운데 지금 가장 낮은
// 것이고, 그것도 없으면 UnmappedBone을 적는다. 옮길 수 없으면 까닭을 issues에 적고 있던 이동을
// 준다. input.match는 쓰지 않는다. 오류: AlignRetargetPose와 같다.
ROCKS_POSERETARGETTOOLS_API Result<Vec3> SnapRetargetPoseToGround(const RetargetAlignInput& input,
                                                                  Name bone,
                                                                  Array<RetargetAlignIssue>& issues,
                                                                  Allocator& allocator) noexcept;

// 리타깃 pose에서 골반의 높이다(cm). 원본의 크기 설정을 곱한 것이라 LowestRetargetPelvis와 견준다.
// 오류: InvalidArgument(AlignRetargetPose와 같다), NotFound(골반이 메시에 없음), OutOfMemory.
ROCKS_POSERETARGETTOOLS_API Result<double> RetargetPelvisHeight(const RetargetAlignSide& side,
                                                                Allocator& allocator) noexcept;

// 골반이 바닥에 있는 메시를 바닥 위로 올리는 골반의 이동이다. lowestPoint는 메시의 경계 상자에서
// 가장 낮은 높이다. 옆으로 옮긴 것은 지킨다.
ROCKS_POSERETARGETTOOLS_API Vec3 LiftRetargetPelvis(const Vec3& pelvisOffset,
                                                    double lowestPoint) noexcept;

} // namespace rocks
