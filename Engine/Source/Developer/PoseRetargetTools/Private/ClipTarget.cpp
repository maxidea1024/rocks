#include "ClipTarget.h"

#include "AssetAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AssetDatabase/AssetAliasTable.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>

namespace rocks::clip_retarget {

namespace {

Result<void> CheckNewPath(AssetService& service, const LogicalPath& path,
                          ClipTarget& out) noexcept {
    const AssetMount mount = service.Packages().Layout().MountOf(path);
    if (service.Packages().ProtectsMount(mount)) {
        out.issue = ClipRetargetIssue::NotWritable;
        out.diagnostic.error = ErrorCode::PermissionDenied;
        return Result<void>::Success();
    }

    auto owner = service.Packages().FindPathOwner(path, AssetId{});
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        out.existing = owner.Value();
        out.issue = ClipRetargetIssue::PathTaken;
        return Result<void>::Success();
    }

    auto aliases = service.Aliases(mount);
    if (!aliases) {
        return Result<void>::Failure(aliases.Error());
    }

    if (aliases.Value()->Find(path.Key()) != AssetAliasNone) {
        out.issue = ClipRetargetIssue::PathTaken;
    }

    return Result<void>::Success();
}

Result<void> CheckOverwrite(EditorPackageSet& set, ClipRetargetKind kind, ObjectHandle skeleton,
                            ClipTarget& out) noexcept {
    // 컴포지션은 파일을 통째로 바꾸므로, 열려 있으면 메모리의 것이 옛 내용으로 남는다.
    const EditorPackageInfo* const info = set.Find(out.existing);
    if (kind == ClipRetargetKind::Composition && info != nullptr) {
        out.issue = info->dirty ? ClipRetargetIssue::UnsavedEdits : ClipRetargetIssue::TargetOpen;
        return Result<void>::Success();
    }

    auto uses = UsesSkeleton(set, out.existing, kind, skeleton, &out.diagnostic);
    if (uses && !uses.Value()) {
        out.issue = ClipRetargetIssue::TargetSkeleton;
        return Result<void>::Success();
    }

    auto step = uses ? Result<void>::Success() : Result<void>::Failure(uses.Error());
    if (step && set.Find(out.existing)->dirty) {
        out.issue = ClipRetargetIssue::UnsavedEdits;
        return step;
    }

    // 컴포지션의 옛 내용은 버려진다. 그것이 가리키던 에셋이 없어졌어도 바꿀 수 있다.
    if (step) {
        step = kind == ClipRetargetKind::Composition
                   ? set.CheckReplaceable(out.existing, &out.diagnostic)
                   : set.CheckWritable(out.existing, &out.diagnostic);
    }

    if (step || step.Error() == ErrorCode::OutOfMemory) {
        return step;
    }

    out.issue = ClipRetargetIssue::NotWritable;
    return Result<void>::Success();
}

} // namespace

Result<bool> UsesSkeleton(EditorPackageSet& set, AssetId id, ClipRetargetKind kind,
                          ObjectHandle skeleton, AssetDiagnostic* failure) noexcept {
    auto opened = OpenAsset(set, id, RetargetAssetType(kind), failure);
    if (!opened) {
        return Result<bool>::Failure(opened.Error());
    }

    bool uses = false;
    auto read =
        ReadAsset<AnimationAsset>(set, opened.Value(), [&](const AnimationAsset& asset) noexcept {
            uses = asset.skeleton.Handle() == skeleton;
            return Result<void>::Success();
        });
    return read ? Result<bool>::Success(uses) : Result<bool>::Failure(read.Error());
}

Result<ClipTarget> CheckClipTarget(AssetService& service, const LogicalPath& path,
                                   ClipRetargetKind kind, bool overwrites,
                                   ObjectHandle skeleton) noexcept {
    ClipTarget out;
    auto step = Result<void>::Success();
    auto found = service.Index().FindByPath(path);
    if (!found && found.Error() == ErrorCode::NotFound) {
        step = CheckNewPath(service, path, out);
    } else if (!found) {
        // 같은 경로의 파일이 둘이다.
        out.issue = ClipRetargetIssue::PathTaken;
    } else {
        const AssetIndexEntry& entry = *found.Value();
        out.existing = entry.id;
        if (entry.type != RetargetAssetType(kind)) {
            out.issue = ClipRetargetIssue::PathTaken;
        } else if (!overwrites) {
            out.issue = ClipRetargetIssue::AlreadyExists;
        } else if (entry.importRecord.present && !entry.importRecord.generated) {
            out.issue = ClipRetargetIssue::Imported;
        } else {
            step = CheckOverwrite(service.Packages(), kind, skeleton, out);
        }
    }

    return step ? Result<ClipTarget>::Success(out) : Result<ClipTarget>::Failure(step.Error());
}

} // namespace rocks::clip_retarget
