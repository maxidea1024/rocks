#pragma once

#include "AssetAccess.h"
#include "OpenedRetarget.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {
class AssetDatabaseLock;
struct AssetDiagnostic;
class EditorPackageSet;
} // namespace rocks

namespace rocks::clip_retarget {

// 대상 뼈대를 고치고 저장할 수 있는지 본다. 오류(Error 로그, failure 진단): 저장하지 않은 편집이
// 있음 Busy, EditorPackageSet::CheckWritable의 것.
Result<void> CheckSkeletonWritable(EditorPackageSet& set, AssetId skeleton,
                                   AssetDiagnostic* failure) noexcept;

// 고친 대상 뼈대를 검증하고 저장한다. SaveSkeletonEdit이 쓴다. 오류: ValidateSkeleton과 저장의 것.
Result<void> StoreSkeleton(EditorPackageSet& set, const AssetDatabaseLock& lock,
                           const OpenedRetarget& assets, AssetDiagnostic* failure) noexcept;

// 대상 뼈대를 고치지 못했음을 알리고, undone이 성공이면 편집 표시를 지운다. SaveSkeletonEdit이
// 쓴다.
void ReportSkeletonFailure(EditorPackageSet& set, AssetId skeleton, ErrorCode error,
                           Result<void> undone) noexcept;

// 대상 뼈대를 add(Skeleton&)로 고치고 저장한다. add는 Result<void>를 돌려주고 실패하면 뼈대를
// 그대로 둔다. 그 뒤가 실패하면 undo(Skeleton&)로 되돌린다. undo는 실패하지 않는다. 오류(Error
// 로그, failure 진단): CheckSkeletonWritable의 것, add의 것, ValidateSkeleton과 저장의 것.
template <class Add, class Undo>
Result<void> SaveSkeletonEdit(EditorPackageSet& set, const AssetDatabaseLock& lock,
                              const OpenedRetarget& assets, const Add& add, const Undo& undo,
                              AssetDiagnostic* failure) noexcept {
    if (auto writable = CheckSkeletonWritable(set, assets.targetSkeletonId, failure); !writable) {
        return writable;
    }

    auto added = EditAsset<Skeleton>(set, assets.targetSkeleton, add);
    if (!added) {
        ReportSkeletonFailure(set, assets.targetSkeletonId, added.Error(), Result<void>::Success());
        return added;
    }

    auto stored = StoreSkeleton(set, lock, assets, failure);
    if (!stored) {
        auto undone =
            EditAsset<Skeleton>(set, assets.targetSkeleton, [&](Skeleton& skeleton) noexcept {
                undo(skeleton);
                return Result<void>::Success();
            });
        ReportSkeletonFailure(set, assets.targetSkeletonId, stored.Error(), Move(undone));
    }

    return stored;
}

} // namespace rocks::clip_retarget
