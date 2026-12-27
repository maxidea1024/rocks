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
    auto owner = service.Packages().FindPathOwner(path, AssetId{});
    if (!owner) {
        return Result<void>::Failure(owner.Error());
    }

    if (!owner.Value().IsNull()) {
        out.existing = owner.Value();
        out.issue = ClipRetargetIssue::PathTaken;
        return Result<void>::Success();
    }

    auto aliases = service.Aliases(service.Packages().Layout().MountOf(path));
    if (!aliases) {
        return Result<void>::Failure(aliases.Error());
    }

    if (aliases.Value()->Find(path.Key()) != AssetAliasNone) {
        out.issue = ClipRetargetIssue::PathTaken;
    }

    return Result<void>::Success();
}

Result<void> CheckOverwrite(EditorPackageSet& set, ClipTarget& out) noexcept {
    auto opened = OpenAsset(set, out.existing, GeneratedType<AnimationClip>::Id(), &out.diagnostic);
    auto step = opened ? Result<void>::Success() : Result<void>::Failure(opened.Error());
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

Result<ClipTarget> CheckClipTarget(AssetService& service, const LogicalPath& path,
                                   bool overwrites) noexcept {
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
            step = CheckOverwrite(service.Packages(), out);
        }
    }

    return step ? Result<ClipTarget>::Success(out) : Result<ClipTarget>::Failure(step.Error());
}

} // namespace rocks::clip_retarget
