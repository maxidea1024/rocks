#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/PoseRetargetIssue.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetTemplate.h>

namespace rocks {

class ObjectRegistry;

// 리타깃 에셋의 잘못을 모두 찾아 out 끝에 더한다(Docs/Design/PoseRetarget 5.1절). 본이 메시에
// 있는지는 보지 않는다(BindRetarget이 본다). 꺼진 step의 칸과 rig 자신의 잘못은 보지 않는다.
// 프로필은 하나씩(과 그 parent) 켜 보고 새로 생기는 잘못을 적는다. 여럿을 함께 켠 조합은 보지
// 않는다.
// assets의 소유 스레드에서 부른다. 오류: retarget이 PoseRetarget이 아니거나 읽지 못함, OutOfMemory.
//
//   Array<PoseRetargetIssue> issues(allocator);
//   if (auto checked = ValidatePoseRetarget(assets, access, asset, issues); !checked) { ... }
//   for (const PoseRetargetIssue& issue : issues) {
//       StringBuilder<128> text(allocator);
//       AppendPoseRetargetIssue(issue, text);
//       Show(text.View());
//   }
ROCKS_POSERETARGET_API Result<void> ValidatePoseRetarget(ObjectRegistry& assets,
                                                         const ObjectAccessContext& access,
                                                         ObjectHandle retarget,
                                                         Array<PoseRetargetIssue>& out) noexcept;

// 에셋의 실행 사본을 만든다. ValidatePoseRetarget이 찾은 잘못과 두 rig의 잘못은 경고 로그로
// 알리고 쓸 수 없는 것만 뺀다. 설정이 덜 된 step은 남고, 메시에 연결할 때 쉰다. 켠 프로필의 값은
// 에셋을 바꾸지 않고 사본에만 들어간다. assets의 소유 스레드에서 부른다. 오류: rig가 비었거나 읽지
// 못함, ValidatePoseRetarget의 것.
//
//   auto made = BuildRetargetTemplate(assets, access, asset, allocator);   // 에셋마다
//   if (!made) { return made.Error(); }
//   auto binding = BindRetarget(made.Value(), {source, target}, allocator); // 메시 짝마다
ROCKS_POSERETARGET_API Result<SharedPtr<const RetargetTemplate>>
BuildRetargetTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                      ObjectHandle retarget, Allocator& allocator,
                      const RetargetBuildOptions& options = {}) noexcept;

} // namespace rocks
