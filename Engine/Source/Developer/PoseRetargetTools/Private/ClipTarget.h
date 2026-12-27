#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <PoseRetargetTools/ClipRetargetIssue.h>
#include <PoseRetargetTools/ClipRetargetKind.h>

namespace rocks {
class AssetService;
class EditorPackageSet;
class LogicalPath;
} // namespace rocks

namespace rocks::clip_retarget {

// 새 경로에 클립이나 컴포지션을 쓸 수 있는지다.
struct ClipTarget {
    ClipRetargetIssue issue = ClipRetargetIssue::None;
    AssetDiagnostic diagnostic;
    // 그 자리에 있는 에셋이다. issue가 없으면 덮어쓸 에셋이고 열려 있다. 없으면 null이다.
    AssetId existing;
};

// kind의 에셋을 path에 쓸 수 있는지 본다. overwrites이면 있는 에셋을 열어 고쳐 쓸 수 있는지까지
// 본다. skeleton은 열린 대상 뼈대다. 오류: 별칭 표를 읽는 오류, OutOfMemory.
Result<ClipTarget> CheckClipTarget(AssetService& service, const LogicalPath& path,
                                   ClipRetargetKind kind, bool overwrites,
                                   ObjectHandle skeleton) noexcept;

// id의 에셋을 열어 skeleton을 쓰는지 본다. 오류(failure 진단): 여는 오류, kind의 에셋이 아님
// TypeMismatch.
Result<bool> UsesSkeleton(EditorPackageSet& set, AssetId id, ClipRetargetKind kind,
                          ObjectHandle skeleton, AssetDiagnostic* failure) noexcept;

} // namespace rocks::clip_retarget
