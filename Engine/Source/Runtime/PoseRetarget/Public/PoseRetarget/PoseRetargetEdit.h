#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/RetargetChainMapRows.h>
#include <PoseRetarget/RetargetChainMatch.h>
#include <PoseRetarget/RetargetPoseUsers.h>
#include <PoseRetarget/RetargetSide.h>

// 리타깃 에셋을 고치는 함수다(Docs/Design/PoseRetarget 5.1절 — UE UIKRetargeterController).
// 편집기와 commandlet이 쓴다. 에셋은 rig가 바뀌어도 스스로 고쳐지지 않으므로 rig를 바꾼 쪽이
// 부른다. retarget은 PoseRetarget 객체다. 바꾼 것을 되돌리는 일과 에셋을 저장할 것으로 표시하는
// 일은 부르는 쪽이 한다. assets의 소유 스레드에서 부른다. 모든 함수의 오류: retarget을 읽지 못함,
// OutOfMemory. 고치는 함수의 오류: Busy(에셋이나 step을 저장하느라 읽는 중).
//
//   // 두 rig를 고른 뒤. 짝이 있어야 채울 목록이 있으므로 짝을 먼저 정한다.
//   (void)MapRetargetChains(assets, access, asset, RetargetChainMatch::SimilarName,
//                           RetargetChainMapRows::Unmapped);
//   (void)AddDefaultRetargetSteps(assets, access, asset);
//
//   // rig를 바꾸거나 rig의 사슬을 더하고 지운 뒤
//   (void)MapRetargetChains(assets, access, asset, RetargetChainMatch::SimilarName,
//                           RetargetChainMapRows::Unmapped);
//   (void)FillRetargetSteps(assets, access, asset);
namespace rocks {

class ObjectRegistry;

// 사슬의 짝을 정한다. 먼저 줄을 대상 rig에 맞춘다: 대상 사슬마다 한 줄이 rig의 차례로 있고, 없는
// 원본 사슬을 적은 줄은 빈다. 줄만 맞추려면 None과 Unmapped를 준다. 오류: NotReady(rig를 하나라도
// 고르지 않았거나, SimilarName인데 assets에 이름 저장소가 없음), InvalidArgument(SimilarName으로
// 견주기에 너무 긴 이름), rig를 읽지 못함. 그때 에셋은 바뀌지 않는다.
ROCKS_POSERETARGET_API Result<void>
MapRetargetChains(ObjectRegistry& assets, const ObjectAccessContext& access, ObjectHandle retarget,
                  RetargetChainMatch match, RetargetChainMapRows rows) noexcept;

// step(에셋의 step이나 그 안의 목표 step) 하나의 목록을 대상 rig의 사슬에 맞춘다. 더한 직후에
// 부른다. 사슬마다 기본값인 줄이 생기고, 새 step에만 넣는 기본값도 들어간다(무기 step의 본). 대상
// rig가 비었거나 읽지 못하면 목록은 그대로다. 오류: NotFound(에셋에 없거나 읽지 못하는 step),
// step의 EditChains의 것.
ROCKS_POSERETARGET_API Result<void> FillRetargetStep(ObjectRegistry& assets,
                                                     const ObjectAccessContext& access,
                                                     ObjectHandle retarget,
                                                     ObjectHandle step) noexcept;

// 모든 step과 목표 step의 목록을 맞춘다. 짝이 바뀐 뒤에 부른다. rig나 rig의 사슬이 바뀌었으면
// MapRetargetChains 다음에 부른다. 거꾸로 부르면 짝이 있어야 하는 목록에 새 사슬이 들어가지 않는다.
// 필요 없어진 줄은 값과 함께 지워진다. 읽지 못하는 step은 건너뛴다. 오류가 나면 그 앞의 step은 이미
// 바뀌었다. 오류: step의 EditChains의 것.
ROCKS_POSERETARGET_API Result<void> FillRetargetSteps(ObjectRegistry& assets,
                                                      const ObjectAccessContext& access,
                                                      ObjectHandle retarget) noexcept;

// side의 rig에서 사슬의 이름을 from에서 to로 바꾼 뒤에 부른다. 짝, 모든 step, 프로필이 새 이름을
// 쓴다. 프로필의 value에 글자로 적은 사슬은 그대로다. 검사가 알린다. from의 줄이 있는 목록에 to의
// 줄도 있으면 to의 것은 전에 지운 사슬이 남긴 것이므로 지운다. 모든 프로필은 목록 하나로 본다. 두
// 쪽이 같은 rig면 쪽마다 부른다. 오류: InvalidArgument(빈 이름). 그 밖에는 FillRetargetSteps와
// 같다.
ROCKS_POSERETARGET_API Result<void> RenameRetargetChain(ObjectRegistry& assets,
                                                        const ObjectAccessContext& access,
                                                        ObjectHandle retarget, RetargetSide side,
                                                        Name from, Name to) noexcept;

// step(에셋의 step이나 그 안의 목표 step)의 이름을 바꾸고 프로필이 새 이름을 쓰게 한다. 새 이름은
// UniqueRetargetStepName으로 고른다. 전에 지운 step이 프로필에 남긴 to의 값은 지운다. 이름이 겹친
// step이면 프로필은 남은 step의 것이다. 오류: InvalidArgument(빈 이름), NotFound(에셋에 없거나 읽지
// 못하는 step), AlreadyExists(다른 step이 쓰는 이름), Busy(저장 중). 오류면 에셋은 바뀌지 않는다.
ROCKS_POSERETARGET_API Result<void> RenameRetargetStep(ObjectRegistry& assets,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle retarget, ObjectHandle step,
                                                       Name to) noexcept;

// step을 목록에서 지우기 직전에 부른다. 프로필에서 step과 그 안의 목표 step에 적은 값을 지운다.
// 두면 나중에 같은 이름으로 더한 step에 듣는다. 이름이 같은 다른 step이 남으면 그 값은 둔다. 오류:
// NotFound(에셋에 없거나 읽지 못하는 step), OutOfMemory, Busy(저장 중). 오류면 에셋은 바뀌지
// 않는다.
//
//   auto cleared = RemoveRetargetStepOverrides(assets, access, retarget, step);
//   if (cleared) { cleared = assets.RemoveReference(access, retarget, data->steps, step); }
ROCKS_POSERETARGET_API Result<void> RemoveRetargetStepOverrides(ObjectRegistry& assets,
                                                                const ObjectAccessContext& access,
                                                                ObjectHandle retarget,
                                                                ObjectHandle step) noexcept;

// side의 리타깃 pose의 이름을 바꾸고, 그 이름을 쓰는 곳이 모두 따르게 한다: 에셋이 고른 pose,
// 프로필이 고른 pose, 대상의 pose를 적는 step의 칸(RetargetStepDefinition::TargetPoseField), 그
// 칸을 바꾸는 프로필의 value. 대소문자만 바꿔도 된다. 이름이 겹친 pose가 있으면 앞의 것을 바꾼다.
// 오류: InvalidArgument(빈 이름), NotFound(없는 pose), AlreadyExists(그쪽의 다른 pose가 쓰는 이름),
// NotReady(step을 고쳐야 하는데 assets에 이름 저장소가 없음). OutOfMemory나 Busy면 step 일부가 이미
// 바뀌었을 수 있다.
//
//   (void)RenameRetargetPose(assets, access, asset, RetargetSide::Target, pose, aPose);
ROCKS_POSERETARGET_API Result<void> RenameRetargetPose(ObjectRegistry& assets,
                                                       const ObjectAccessContext& access,
                                                       ObjectHandle retarget, RetargetSide side,
                                                       Name from, Name to) noexcept;

// side의 리타깃 pose를 쓰는 곳이다. 지우기 전에 사용자에게 알릴 때 쓴다. 에셋은 바뀌지 않는다. 읽지
// 못하는 step은 건너뛴다. 오류: InvalidArgument(빈 이름), OutOfMemory.
ROCKS_POSERETARGET_API Result<RetargetPoseUsers>
FindRetargetPoseUsers(ObjectRegistry& assets, const ObjectAccessContext& access,
                      ObjectHandle retarget, RetargetSide side, Name pose) noexcept;

// 에셋의 어느 step도 쓰지 않는 이름이다. base를 쓰고 있으면 `IK_1`, `IK_2`처럼 번호를 센다. 있는
// step의 이름을 바꿀 때는 그 step을 ignoredStep에 준다. 자기 이름은 겹친 것으로 세지 않는다. 오류:
// InvalidArgument(빈 이름), NotReady(assets에 이름 저장소가 없음).
ROCKS_POSERETARGET_API Result<Name> UniqueRetargetStepName(ObjectRegistry& assets,
                                                           const ObjectAccessContext& access,
                                                           ObjectHandle retarget, StringView base,
                                                           ObjectHandle ignoredStep = {}) noexcept;

// 골반, 사슬, IK, 루트 모션 step을 목록 끝에 차례대로 더하고 이름과 목록을 채운다. 사슬의 짝은
// 만들지 않는다. 짝이 없으면 아무 사슬도 움직이지 않으므로 MapRetargetChains를 먼저 부른다. 오류가
// 나면 그 앞의 step은 이미 들어갔고, 목록을 채우다 실패한 step도 들어가 있다. 오류:
// UniqueRetargetStepName과 FillRetargetStep의 것.
ROCKS_POSERETARGET_API Result<void> AddDefaultRetargetSteps(ObjectRegistry& assets,
                                                            const ObjectAccessContext& access,
                                                            ObjectHandle retarget) noexcept;

} // namespace rocks
