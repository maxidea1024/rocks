#include "ClipAssetWriter.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "ClipTarget.h"
#include "LoadedClip.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Skeleton.generated.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Diagnostics/Log.h>
#include <PoseRetargetTools/ClipRetargetItem.h>

namespace rocks::clip_retarget {

ClipAssetWriter::ClipAssetWriter(AssetService& service, const AssetDatabaseLock& lock,
                                 ObjectHandle skeleton, Allocator& allocator) noexcept
    : service_(&service), lock_(&lock), skeleton_(skeleton), allocator_(&allocator),
      staged_(allocator) {
}

Result<void> ClipAssetWriter::Open(ClipRetargetItem& item, AssetId base) noexcept {
    id_ = AssetId{};
    asset_ = ObjectHandle{};
    base_ = ObjectHandle{};
    isNew_ = false;
    wasOpen_ = false;
    isExchanged_ = false;
    hasReferences_ = false;
    staged_.Clear();

    auto step = OpenTarget(item);
    return step ? OpenBase(item, base) : Move(step);
}

Result<void> ClipAssetWriter::Store(ClipRetargetItem& item, LoadedClip& clip) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto step = StageTracks(item, clip);
    if (step) {
        step = StoreFields(item, clip);
    }

    if (step) {
        step = set.MarkDirty(id_);
    }

    if (step) {
        step = set.Save(id_, *lock_, EditorSaveOptions{}, nullptr, &item.diagnostic);
    }

    if (!step) {
        Undo(item, clip);
        return step;
    }

    WarnEventSettings(item);
    item.target = id_;
    return step;
}

Result<void> ClipAssetWriter::OpenTarget(ClipRetargetItem& item) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto path = set.Layout().ParsePath(item.targetPath.View());
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    wasOpen_ = item.overwrites && set.Find(item.target) != nullptr;
    auto target = CheckClipTarget(*service_, path.Value(), ClipRetargetKind::Clip, item.overwrites,
                                  skeleton_);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    // 계획한 뒤에 자리가 바뀌었을 수 있다. 덮어쓰려던 클립이 없어졌어도 새로 만들지 않는다.
    const AssetId planned = item.overwrites ? item.target : AssetId{};
    if (target.Value().issue != ClipRetargetIssue::None || !(target.Value().existing == planned)) {
        item.issue = target.Value().issue != ClipRetargetIssue::None ? target.Value().issue
                                                                     : ClipRetargetIssue::NotFound;
        item.diagnostic = target.Value().diagnostic;
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!item.overwrites) {
        auto id = AssetId::TryNew();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        auto made = set.Create(path.Value(), GeneratedType<AnimationClip>::Id(), id.Value(),
                               &item.diagnostic);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        id_ = id.Value();
        isNew_ = true;
    } else {
        id_ = planned;
    }

    auto opened = OpenAsset(set, id_, GeneratedType<AnimationClip>::Id(), &item.diagnostic);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    asset_ = opened.Value();
    return Result<void>::Success();
}

Result<void> ClipAssetWriter::OpenBase(ClipRetargetItem& item, AssetId base) noexcept {
    if (item.baseClip.IsNull()) {
        return Result<void>::Success();
    }

    if (item.baseClip == item.source) {
        base_ = asset_;
        return Result<void>::Success();
    }

    // 이미 있던 기준 클립은 계획한 뒤에 바뀌었을 수 있다.
    auto uses = UsesSkeleton(service_->Packages(), base, ClipRetargetKind::Clip, skeleton_,
                             &item.diagnostic);
    if (uses && !uses.Value()) {
        item.issue = ClipRetargetIssue::DependencyFailed;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto opened =
        OpenAsset(service_->Packages(), base, GeneratedType<AnimationClip>::Id(), &item.diagnostic);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    base_ = opened.Value();
    return Result<void>::Success();
}

Result<void> ClipAssetWriter::StageTracks(ClipRetargetItem& item, LoadedClip& clip) noexcept {
    EditorPackageSet& set = service_->Packages();
    Allocator& objects = set.Registry().ObjectAllocator();
    MemoryBulkSource bulk(*allocator_);
    ClipSourceData stored(objects);
    ClipDiagnostic failure;
    if (auto written =
            StoreClipSource(clip.made.source, bulk, *set.Registry().Names(), stored, &failure);
        !written) {
        item.diagnostic = {.code = failure.code, .error = written.Error(), .asset = item.source};
        return written;
    }

    for (ClipBoneTrack& track : stored.boneTracks) {
        BulkDataRef* const refs[] = {&track.translation, &track.rotation, &track.scale};
        for (BulkDataRef* const ref : refs) {
            auto bytes = bulk.ReadBulk(*ref);
            if (!bytes) {
                return Result<void>::Failure(bytes.Error());
            }

            Array<uint8> copy(objects);
            if (auto copied = copy.TryAppend(bytes.Value()); !copied) {
                return copied;
            }

            // 더한 뒤에 적지 못하면 뗄 수 없으므로 자리를 먼저 잡는다.
            if (auto reserved = staged_.TryEnsureCapacity(staged_.Size() + 1); !reserved) {
                return reserved;
            }

            auto added = set.StageBulk(id_, Move(copy));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            *ref = added.Value();
            (void)staged_.TryPushBack(added.Value());
        }
    }

    clip.fields.source.boneTracks = Move(stored.boneTracks);
    return Result<void>::Success();
}

Result<void> ClipAssetWriter::StoreFields(ClipRetargetItem& item, LoadedClip& clip) noexcept {
    return EditAsset<AnimationClip>(
        service_->Packages(), asset_, [&](AnimationClip& target) noexcept -> Result<void> {
            oldSkeleton_ = target.skeleton.Handle();
            oldBase_ = target.additive.basePoseClip.Handle();
            hasReferences_ = true;
            if (auto set = SetReferences(target, skeleton_, base_); !set) {
                return set;
            }

            clip.fields.Exchange(target);
            isExchanged_ = true;
            SortClipEvents(target);
            SortClipSyncMarkers(target);
            ClipDiagnostic failure;
            auto valid = ValidateAnimationClip(target, *allocator_, &failure);
            if (!valid) {
                item.diagnostic = {
                    .code = failure.code, .error = valid.Error(), .asset = item.source};
            }

            return valid;
        });
}

void ClipAssetWriter::WarnEventSettings(const ClipRetargetItem& item) noexcept {
    EditorPackageSet& set = service_->Packages();
    ClipDiagnostic found;
    (void)ReadAsset<Skeleton>(set, skeleton_, [&](const Skeleton& skeleton) noexcept {
        return ReadAsset<AnimationClip>(set, asset_, [&](const AnimationClip& clip) noexcept {
            return ValidateClipEventSettings(clip.events.View(), skeleton, &found);
        });
    });
    if (found.settingsIssue != nullptr) {
        Log::Warning(LogClipRetarget, "{}: the new clip cannot be cooked: event {}: {}",
                     item.targetPath.View(), found.index, found.settingsIssue);
    }
}

Result<void> ClipAssetWriter::SetReferences(AnimationClip& clip, ObjectHandle skeleton,
                                            ObjectHandle base) noexcept {
    EditorPackageSet& set = service_->Packages();
    ObjectRegistry& registry = set.Registry();
    auto step = registry.SetReference(set.Access(), asset_, clip.skeleton, skeleton);
    if (step) {
        step = registry.SetReference(set.Access(), asset_, clip.additive.basePoseClip, base);
    }

    return step;
}

void ClipAssetWriter::Undo(ClipRetargetItem& item, LoadedClip& clip) noexcept {
    // 새 클립은 여기서 닫지 않는다. 하나만 닫으면 편집기의 실행 취소 기록이 모두 사라진다.
    if (isNew_) {
        return;
    }

    if (auto undone = Restore(clip); !undone) {
        Log::Error(LogClipRetarget, "{}: cannot restore the clip after a failed write: {}",
                   item.targetPath.View(), ErrorCodeName(undone.Error()));
    }
}

Result<void> ClipAssetWriter::Restore(LoadedClip& clip) noexcept {
    EditorPackageSet& set = service_->Packages();
    auto step = Result<void>::Success();
    if (hasReferences_) {
        step = EditAsset<AnimationClip>(set, asset_, [&](AnimationClip& target) noexcept {
            if (isExchanged_) {
                clip.fields.Exchange(target);
            }

            return SetReferences(target, oldSkeleton_, oldBase_);
        });
    }

    for (const BulkDataRef& ref : staged_) {
        if (auto removed = set.UnstageBulk(id_, ref); !removed && step) {
            step = Result<void>::Failure(removed.Error());
        }
    }

    // 계획과 쓰기 앞에서 저장하지 않은 편집이 없음을 봤다. 되돌리지 못했어도 이번에 연 것이면 곧
    // 닫히므로 편집으로 남기지 않는다. 남기면 함께 연 패키지가 모두 닫히지 않는다.
    if (step || !wasOpen_) {
        auto cleared = set.SetDirty(id_, false);
        return step ? Move(cleared) : Move(step);
    }

    return step;
}

} // namespace rocks::clip_retarget
