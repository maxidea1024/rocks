#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <PoseRetargetTools/ClipRetargetRig.h>

namespace rocks {
struct AssetDiagnostic;
struct ClipRetargetPlan;
class EditorPackageSet;
} // namespace rocks

namespace rocks::clip_retarget {

struct OpenedRetarget;

// 계획의 프로필로 리타깃을 만들어 열어 둔 두 메시에 연결한다. warnsIssues이면 에셋의 잘못을 경고로
// 알린다. 오류(Error 로그, failure 진단): BuildRetargetTemplate과 ClipRetargetRig::Build의 것.
Result<SharedPtr<const ClipRetargetRig>>
BuildPlanRig(EditorPackageSet& set, const OpenedRetarget& assets, const ClipRetargetPlan& plan,
             bool warnsIssues, Allocator& allocator, AssetDiagnostic* failure) noexcept;

// rig에서 쓰지 못하는 사슬과 step을 경고로 알린다. 오류: OutOfMemory.
Result<void> WarnBindIssues(EditorPackageSet& set, const ClipRetargetRig& rig,
                            AssetId retarget) noexcept;

} // namespace rocks::clip_retarget
