#include "SkeletonEdit.h"

#include "ClipRetargetLog.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::clip_retarget {

Result<void> CheckSkeletonWritable(EditorPackageSet& set, AssetId skeleton,
                                   AssetDiagnostic* failure) noexcept {
    const EditorPackageInfo* info = set.Find(skeleton);
    if (info != nullptr && info->dirty) {
        Log::Error(LogClipRetarget,
                   "Retargeting must change the target skeleton {}, but it has unsaved edits",
                   skeleton);
        return FailAsset<void>(failure, AssetDiagnosticCode::None, ErrorCode::Busy, skeleton);
    }

    auto writable = set.CheckWritable(skeleton, failure);
    if (!writable) {
        Log::Error(LogClipRetarget,
                   "Retargeting must change the target skeleton {}, but it cannot be saved: {}",
                   skeleton, ErrorCodeName(writable.Error()));
    }

    return writable;
}

Result<void> StoreSkeleton(EditorPackageSet& set, const AssetDatabaseLock& lock,
                           const OpenedRetarget& assets, AssetDiagnostic* failure) noexcept {
    ObjectRegistry& registry = set.Registry();
    auto step =
        ReadAsset<Skeleton>(set, assets.targetSkeleton, [&](const Skeleton& skeleton) noexcept {
            return ValidateSkeleton(skeleton, *registry.Names(), registry.ObjectAllocator());
        });
    if (step) {
        step = set.MarkDirty(assets.targetSkeletonId);
    }

    if (step) {
        step = set.Save(assets.targetSkeletonId, lock, EditorSaveOptions{}, nullptr, failure);
    }

    return step;
}

void ReportSkeletonFailure(EditorPackageSet& set, AssetId skeleton, ErrorCode error,
                           Result<void> undone) noexcept {
    Log::Error(LogClipRetarget, "Cannot change the target skeleton {}: {}", skeleton,
               ErrorCodeName(error));
    if (undone) {
        undone = set.SetDirty(skeleton, false);
    }

    if (!undone) {
        Log::Error(LogClipRetarget, "Cannot restore the target skeleton {}: {}", skeleton,
                   ErrorCodeName(undone.Error()));
    }
}

} // namespace rocks::clip_retarget
