#include "ClipTarget.h"

#include "AssetAccess.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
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

Result<void> CheckOverwrite(EditorPackageSet& set, ObjectHandle skeleton,
                            ClipTarget& out) noexcept {
    auto uses = UsesSkeleton(set, out.existing, skeleton, &out.diagnostic);
    if (uses && !uses.Value()) {
        out.issue = ClipRetargetIssue::TargetSkeleton;
        return Result<void>::Success();
    }

    auto step = uses ? Result<void>::Success() : Result<void>::Failure(uses.Error());
    if (step && set.Find(out.existing)->dirty) {
        out.issue = ClipRetargetIssue::UnsavedEdits;
        return step;
    }

    if (step) {
        step = set.CheckWritable(out.existing, &out.diagnostic);
    }

    if (step || step.Error() == ErrorCode::OutOfMemory) {
        return step;
    }

    out.issue = ClipRetargetIssue::NotWritable;
    return Result<void>::Success();
}

} // namespace

Result<bool> UsesSkeleton(EditorPackageSet& set, AssetId id, ObjectHandle skeleton,
                          AssetDiagnostic* failure) noexcept {
    auto opened = OpenAsset(set, id, GeneratedType<AnimationClip>::Id(), failure);
    if (!opened) {
        return Result<bool>::Failure(opened.Error());
    }

    bool uses = false;
    auto read =
        ReadAsset<AnimationClip>(set, opened.Value(), [&](const AnimationClip& clip) noexcept {
            uses = clip.skeleton.Handle() == skeleton;
            return Result<void>::Success();
        });
    return read ? Result<bool>::Success(uses) : Result<bool>::Failure(read.Error());
}

Result<ClipTarget> CheckClipTarget(AssetService& service, const LogicalPath& path, bool overwrites,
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
        if (entry.type != GeneratedType<AnimationClip>::Id()) {
            out.issue = ClipRetargetIssue::PathTaken;
        } else if (!overwrites) {
            out.issue = ClipRetargetIssue::AlreadyExists;
        } else if (entry.importRecord.present && !entry.importRecord.generated) {
            out.issue = ClipRetargetIssue::Imported;
        } else {
            step = CheckOverwrite(service.Packages(), skeleton, out);
        }
    }

    return step ? Result<ClipTarget>::Success(out) : Result<ClipTarget>::Failure(step.Error());
}

} // namespace rocks::clip_retarget
