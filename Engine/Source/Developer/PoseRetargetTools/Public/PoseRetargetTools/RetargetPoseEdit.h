#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetSide.h>

// 리타깃 pose를 고치는 함수다(Docs/Design/PoseRetarget 7.3절 — UE UIKRetargeterController의 pose
// 함수). 에셋 객체만 고친다. 실행 취소와 저장할 것으로 표시하는 일은 부르는 쪽이 한다. 이름을
// 바꾸는 일은 step도 고치므로 RenameRetargetPose(PoseRetargetEdit.h)에 있다. 에셋의 소유 스레드에서
// 부른다.
//
//   // 기준 pose를 고른 채 팔을 돌리면 "Default Pose"를 만들어 적는다.
//   auto pose = EditableRetargetPose(*retarget, RetargetSide::Target, names);
//   if (pose) {
//       auto changed = SetRetargetBoneRotation(*retarget, RetargetSide::Target, pose.Value(), arm,
//                                              rotation, boneNames);
//   }
namespace rocks {

class NamePool;

// 기준 pose를 고칠 때 만드는 pose의 이름이다.
inline constexpr StringView DefaultRetargetPoseName = "Default Pose";

// side의 pose의 목록과, 고른 pose의 이름이다. 이름이 비면 메시의 기준 pose다.
ROCKS_POSERETARGETTOOLS_API Array<RetargetPose>& RetargetPosesOf(PoseRetarget& retarget,
                                                                 RetargetSide side) noexcept;
ROCKS_POSERETARGETTOOLS_API const Array<RetargetPose>& RetargetPosesOf(const PoseRetarget& retarget,
                                                                       RetargetSide side) noexcept;
ROCKS_POSERETARGETTOOLS_API Name& SelectedRetargetPose(PoseRetarget& retarget,
                                                       RetargetSide side) noexcept;
ROCKS_POSERETARGETTOOLS_API Name SelectedRetargetPose(const PoseRetarget& retarget,
                                                      RetargetSide side) noexcept;

// name인 첫 pose다. 이름이 비었거나 없으면 nullptr이다. 목록을 바꾸면 쓸 수 없다.
ROCKS_POSERETARGETTOOLS_API RetargetPose* FindRetargetPose(PoseRetarget& retarget,
                                                           RetargetSide side, Name name) noexcept;
ROCKS_POSERETARGETTOOLS_API const RetargetPose*
FindRetargetPose(const PoseRetarget& retarget, RetargetSide side, Name name) noexcept;

// 빈 pose를 끝에 더하고 고른다. 지은 이름을 준다. 이름이 겹치면 번호를 센다. 오류:
// InvalidArgument(빈 이름), names의 오류, OutOfMemory. 오류면 에셋은 바뀌지 않는다.
ROCKS_POSERETARGETTOOLS_API Result<Name> AddRetargetPose(PoseRetarget& retarget, RetargetSide side,
                                                         StringView name, NamePool& names) noexcept;

// from을 복제해 끝에 더하고 고른다. from이 비면(기준 pose) 빈 pose를 만든다. 오류: NotFound(없는
// pose). 그 밖에는 AddRetargetPose와 같다.
ROCKS_POSERETARGETTOOLS_API Result<Name> DuplicateRetargetPose(PoseRetarget& retarget,
                                                               RetargetSide side, Name from,
                                                               StringView name,
                                                               NamePool& names) noexcept;

// 고른 pose의 이름이다. 기준 pose거나 없는 pose를 골랐으면 DefaultRetargetPoseName으로 빈 pose를
// 만들어 고른다. pose를 고치기 직전에 부른다. 오류: AddRetargetPose와 같다.
ROCKS_POSERETARGETTOOLS_API Result<Name>
EditableRetargetPose(PoseRetarget& retarget, RetargetSide side, NamePool& names) noexcept;

// pose를 지운다. 고른 pose였으면 기준 pose를 고른다. step과 프로필이 적은 이름은 그대로다. 쓰는
// 곳은 지우기 전에 FindRetargetPoseUsers로 본다. 없는 pose면 거짓이다.
ROCKS_POSERETARGETTOOLS_API bool RemoveRetargetPose(PoseRetarget& retarget, RetargetSide side,
                                                    Name name) noexcept;

// pose에서 bones의 회전을 지운다. bones가 비면 모두 지운다. 골반이 들면 골반의 이동도 지운다.
// pelvis는 그쪽 rig의 골반이다. 바뀐 것이 없으면 거짓이다.
ROCKS_POSERETARGETTOOLS_API bool ResetRetargetPose(PoseRetarget& retarget, RetargetSide side,
                                                   Name pose, Span<const Name> bones,
                                                   Name pelvis) noexcept;

// pose에서 본 하나의 회전을 적는다. rotation은 기준 pose의 회전 뒤에 본의 축으로 더 돌리는 것이고,
// 길이는 1이 아니어도 된다. 0.05도보다 작으면 줄을 지운다. 새 줄은 boneOrder(뼈대의 본, 부모가
// 먼저)의 차례에 넣는다. 거기 없는 본은 끝이다. 바뀐 것이 없으면 거짓이다. 오류: NotFound(없는
// pose), InvalidArgument(빈 본, 유한하지 않거나 길이가 0인 회전), OutOfMemory.
ROCKS_POSERETARGETTOOLS_API Result<bool>
SetRetargetBoneRotation(PoseRetarget& retarget, RetargetSide side, Name pose, Name bone,
                        const Quatd& rotation, Span<const Name> boneOrder) noexcept;

// pose에서 골반을 메시 공간으로 옮긴 거리를 적는다(cm). 바뀐 것이 없으면 거짓이다. 오류:
// NotFound(없는 pose), InvalidArgument(유한하지 않은 거리).
ROCKS_POSERETARGETTOOLS_API Result<bool> SetRetargetPelvisOffset(PoseRetarget& retarget,
                                                                 RetargetSide side, Name pose,
                                                                 const Vec3& offset) noexcept;

} // namespace rocks
