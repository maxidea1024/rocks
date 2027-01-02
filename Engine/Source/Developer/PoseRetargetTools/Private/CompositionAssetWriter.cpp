#include "CompositionAssetWriter.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "ClipTarget.h"
#include "CompositionClips.h"
#include "MergedCompositionCopy.h"
#include "OpenedPackages.h"
#include "OpenedRetarget.h"
#include "SkeletonSlots.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Composition/AnimationCompositionValidation.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorDuplicateOptions.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <PoseRetargetTools/ClipRetargetItem.h>

namespace rocks::clip_retarget {

namespace {

bool IsSameList(Span<const AssetId> left, Span<const AssetId> right) noexcept {
    bool isSame = left.Size() == right.Size();
    for (usize index = 0; isSame && index < left.Size(); ++index) {
        isSame = left[index] == right[index];
    }

    return isSame;
}

} // namespace

CompositionAssetWriter::CompositionAssetWriter(AssetService& service, const AssetDatabaseLock& lock,
                                               const OpenedRetarget& assets,
                                               Allocator& allocator) noexcept
    : service_(&service), lock_(&lock), assets_(&assets), allocator_(&allocator),
      remap_(allocator) {
}

Result<void> CompositionAssetWriter::CheckTarget(ClipRetargetItem& item) noexcept {
    // 덮어쓸 에셋을 열어 보고 곧 닫는다. 열려 있으면 교체할 수 없다.
    OpenedPackages opened(service_->Packages(), *allocator_);
    if (auto begun = opened.Begin(); !begun) {
        return begun;
    }

    auto path = service_->Packages().Layout().ParsePath(item.targetPath.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto target = CheckClipTarget(*service_, path.Value(), ClipRetargetKind::Composition,
                                  item.overwrites, assets_->targetSkeleton);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    const AssetId planned = item.overwrites ? item.target : AssetId{};
    if (target.Value().issue == ClipRetargetIssue::None && target.Value().existing == planned) {
        return Result<void>::Success();
    }

    item.issue = target.Value().issue != ClipRetargetIssue::None ? target.Value().issue
                                                                 : ClipRetargetIssue::NotFound;
    item.diagnostic = target.Value().diagnostic;
    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

Result<void> CompositionAssetWriter::Open(ClipRetargetItem& item) noexcept {
    if (auto checked = CheckTarget(item); !checked) {
        return checked;
    }

    EditorPackageSet& set = service_->Packages();
    auto opened = OpenAsset(set, item.source, RetargetAssetType(ClipRetargetKind::Composition),
                            &item.diagnostic);
    if (!opened) {
        item.issue = ClipRetargetIssue::Unreadable;
        return Result<void>::Failure(opened.Error());
    }

    CompositionClips clips(*allocator_);
    if (auto read = ReadCompositionClips(set, opened.Value(), clips); !read) {
        return read;
    }

    if (clips.skeleton != assets_->sourceSkeleton) {
        item.issue = ClipRetargetIssue::OtherSkeleton;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (const ClipRetargetIssue issue = FindCopyIssue(set, item.source, item.diagnostic);
        issue != ClipRetargetIssue::None) {
        item.issue = issue;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    if (clips.isMissing || !IsSameList(clips.ids.View(), item.clips.View())) {
        item.issue = ClipRetargetIssue::DependencyFailed;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    source_ = opened.Value();
    isChild_ = clips.isChild;
    return AddRemap(assets_->sourceSkeletonId, assets_->targetSkeletonId);
}

Result<void> CompositionAssetWriter::SaveSlots(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = service_->Packages();
    Array<RetargetSlot> slots(*allocator_);
    auto step = FindMissingSlots(set, *assets_, source_, slots);
    return step ? SaveMissingSlots(set, *lock_, *assets_, slots.View(), failure) : Move(step);
}

Result<void> CompositionAssetWriter::AddRemap(AssetId from, AssetId to) noexcept {
    if (from.IsNull() || from == to) {
        return Result<void>::Success();
    }

    return remap_.TryPushBack(PackageAssetRemap{from, to});
}

Result<void> CompositionAssetWriter::Store(ClipRetargetItem& item) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto path = set.Layout().ParsePath(item.targetPath.View());
    auto id = item.overwrites ? Result<AssetId>::Success(item.target) : AssetId::TryNew();
    if (!path || !id) {
        return Result<void>::Failure(path ? id.Error() : path.Error());
    }

    MergedCompositionCopy merged(set);
    if (isChild_) {
        if (auto made = merged.Make(source_, &item.diagnostic); !made) {
            return made;
        }
    }

    algo::Sort(remap_.View(),
               [](const PackageAssetRemap& left, const PackageAssetRemap& right) noexcept {
                   return GuidLess(left.from.value, right.from.value);
               });
    EditorDuplicateOptions options;
    options.remap = remap_.View();
    options.overwrites = item.overwrites;
    // 새 컴포지션을 다시 임포트하면 원본 뼈대의 것으로 돌아간다.
    options.dropsImportRecord = true;
    auto made = set.Duplicate(isChild_ ? merged.Id() : item.source, path.Value(), id.Value(),
                              options, *lock_, nullptr, &item.diagnostic);
    if (made) {
        item.target = id.Value();
    }

    return made;
}

Result<void> CompositionAssetWriter::Check(ClipRetargetItem& item) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto opened = OpenAsset(set, item.target, RetargetAssetType(ClipRetargetKind::Composition),
                            &item.diagnostic);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    auto step = ReadAsset<AnimationComposition>(
        set, opened.Value(), [&](const AnimationComposition& value) noexcept {
            return CollectAnimationCompositionIssues(set.Registry(), set.Access(), value,
                                                     item.compositionIssues);
        });
    for (const AnimationCompositionDiagnostic& found : item.compositionIssues) {
        // 이벤트의 설정이 새 스켈레톤에 없는 본을 가리키는 경우처럼 어긴 규칙이 있으면 함께 적는다.
        Log::Warning(LogClipRetarget, "{}: the new composition cannot play: {} ({}, {}) {} {}",
                     item.targetPath.View(), AnimationCompositionIssueName(found.issue),
                     found.index, found.related,
                     found.clipIssue == ClipIssue::None ? "" : ClipIssueName(found.clipIssue),
                     found.settingsIssue == nullptr ? "" : found.settingsIssue);
    }

    return step;
}

} // namespace rocks::clip_retarget
