#include "ClipRetargetRunner.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "ClipTarget.h"
#include "CompositionAssetWriter.h"
#include "OpenedPackages.h"
#include "PlanRig.h"
#include "RetargetSourcePose.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetTools/ClipRetarget.h>
#include <Progress/ProgressParallelFor.h>
#include <Progress/ProgressScope.h>
#include <Task/WorkerScheduler.h>

namespace rocks::clip_retarget {

namespace {

// 에셋을 이만큼 읽을 때마다 닫은 패키지의 메모리를 거둔다.
constexpr usize AssetsPerCollect = 64;

} // namespace

ClipRetargetRunner::ClipRetargetRunner(const ClipRetargetContext& context, ClipRetargetPlan& plan,
                                       Allocator& allocator) noexcept
    : context_(context), plan_(&plan), allocator_(&allocator), rows_(allocator), group_(allocator),
      written_(allocator), isKept_(allocator) {
}

Result<void> ClipRetargetRunner::Run(AssetDiagnostic* failure) noexcept {
    auto step = Result<void>::Success();
    {
        OpenedPackages opened(context_.service->Packages(), *allocator_);
        step = opened.Begin();
        if (step) {
            opened_ = &opened;
            step = RunOpened(failure);
            opened_ = nullptr;
        }
    }

    // 연 패키지를 닫은 뒤라야 지울 에셋을 붙잡은 것이 없다.
    if (!step) {
        RemoveCreated();
    }

    return step;
}

Result<void> ClipRetargetRunner::RunOpened(AssetDiagnostic* failure) noexcept {
    auto step = IndexItems();
    if (step) {
        step = BuildRig(failure);
    }

    if (!step) {
        return step;
    }

    const usize groupSize = math::Max<usize>(context_.scheduler->Stats().workerCount, 1);
    ProgressScope progress(static_cast<double>(plan_->items.Size()));
    for (usize next = 0; step && next < plan_->items.Size();) {
        step = context_.cancel.CheckCancelled();
        if (step && plan_->items[next].kind == ClipRetargetKind::Composition) {
            progress.EnterStep(1.0);
            step = RunComposition(next, failure);
            ++next;
        } else if (step) {
            step = RunGroup(next, groupSize, progress, failure);
        }

        if (step) {
            CollectClosed();
        }
    }

    return step;
}

Result<void> ClipRetargetRunner::IndexItems() noexcept {
    for (usize index = 0; index < plan_->items.Size(); ++index) {
        if (auto added = rows_.Insert(plan_->items[index].source, index); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    if (auto sized = isKept_.TryResize(plan_->items.Size()); !sized) {
        return sized;
    }

    return written_.TryReserve(plan_->items.Size());
}

Result<void> ClipRetargetRunner::BuildRig(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = context_.service->Packages();
    if (auto opened =
            assets_.Open(set, plan_->retarget, plan_->sourceMesh, plan_->targetMesh, failure);
        !opened) {
        return opened;
    }

    auto rig = BuildPlanRig(set, assets_, *plan_, false, *allocator_, failure);
    if (!rig) {
        return Result<void>::Failure(rig.Error());
    }

    rig_ = Move(rig).Value();
    // 계획한 뒤에 리타깃이나 메시가 바뀌었을 수 있다.
    plan_->bindIssues.Clear();
    return plan_->bindIssues.TryAppend(rig_->Binding()->Issues());
}

bool ClipRetargetRunner::IsBaseReady(const ClipRetargetItem& item, bool isLoaded) const noexcept {
    if (item.baseClip.IsNull() || item.baseClip == item.source) {
        return true;
    }

    const usize* const row = rows_.Find(item.baseClip);
    if (row == nullptr) {
        return false;
    }

    const ClipRetargetItem& base = plan_->items[*row];
    if (base.state == ClipRetargetState::Written || base.state == ClipRetargetState::Reused) {
        return true;
    }

    if (isLoaded || base.state != ClipRetargetState::Planned) {
        return false;
    }

    for (const LoadedClip& clip : group_) {
        if (clip.item == *row) {
            return true;
        }
    }

    return false;
}

void ClipRetargetRunner::Fail(ClipRetargetItem& item, ClipRetargetIssue issue,
                              ErrorCode error) noexcept {
    item.state = ClipRetargetState::Failed;
    if (item.issue == ClipRetargetIssue::None) {
        item.issue = issue;
    }

    if (item.diagnostic.error == ErrorCode::None) {
        item.diagnostic.error = error;
    }

    Log::Error(LogClipRetarget, "{}: the new asset is not made: {} ({}, {})",
               item.sourcePath.View(), ClipRetargetIssueName(item.issue),
               ErrorCodeName(item.diagnostic.error), AssetDiagnosticName(item.diagnostic.code));
}

Result<void> ClipRetargetRunner::RunGroup(usize& next, usize groupSize, ProgressScope& progress,
                                          AssetDiagnostic* failure) noexcept {
    OpenedPackages opened(context_.service->Packages(), *allocator_);
    if (auto begun = opened.Begin(); !begun) {
        return begun;
    }

    const usize first = next;
    group_.Clear();
    for (; next < plan_->items.Size() && group_.Size() < groupSize; ++next) {
        const ClipRetargetItem& item = plan_->items[next];
        if (item.kind != ClipRetargetKind::Clip) {
            break;
        }

        if (item.state != ClipRetargetState::Planned || item.issue != ClipRetargetIssue::None) {
            continue;
        }

        if (auto loaded = LoadItem(next); !loaded) {
            return loaded;
        }

        progress.Tick();
    }

    progress.EnterStep(static_cast<double>(next - first));
    if (auto computed = ComputeGroup(progress); !computed) {
        return computed;
    }

    return WriteGroup(opened, failure);
}

Result<void> ClipRetargetRunner::LoadItem(usize index) noexcept {
    EditorPackageSet& set = context_.service->Packages();
    ClipRetargetItem& item = plan_->items[index];
    if (!IsBaseReady(item, false)) {
        Fail(item, ClipRetargetIssue::DependencyFailed, ErrorCode::DependencyFailed);
        return Result<void>::Success();
    }

    // 묶음의 자리가 없으면 어느 클립도 만들 수 없으므로 실행을 멈춘다.
    LoadedClip clip(*allocator_, set.Registry().ObjectAllocator());
    clip.item = index;
    if (auto reserved = group_.TryEnsureCapacity(group_.Size() + 1); !reserved) {
        return reserved;
    }

    ++readAssets_;
    auto loaded =
        LoadClip(set, assets_, rig_->Source(), rig_->Binding()->Template().curves, item, clip);
    if (!loaded || item.issue != ClipRetargetIssue::None) {
        Fail(item, ClipRetargetIssue::Unreadable,
             loaded ? ErrorCode::InvalidArgument : loaded.Error());
        return Result<void>::Success();
    }

    return group_.TryPushBack(Move(clip));
}

Result<void> ClipRetargetRunner::ComputeGroup(ProgressScope& progress) noexcept {
    auto counter = progress.MakeCounter(group_.Size());
    if (!counter) {
        return Result<void>::Failure(counter.Error());
    }

    auto computed = ProgressParallelFor(*context_.scheduler, *allocator_, group_.Size(),
                                        counter.Value(), [&](usize index) noexcept {
                                            LoadedClip& clip = group_[index];
                                            ClipRetargetInput input;
                                            input.rig = rig_.Get();
                                            input.playback = &clip.playback;
                                            input.binding = &clip.binding;
                                            input.additiveType = clip.fields.additiveType;
                                            input.additiveBasePose = clip.fields.additiveBasePose;
                                            input.gameValues = plan_->gameValues.View();
                                            input.keepsOnlyMovedBones = plan_->keepsOnlyMovedBones;
                                            input.cancel = context_.cancel;
                                            auto made = RetargetClip(input, *allocator_, clip.made);
                                            clip.error = made ? ErrorCode::None : made.Error();
                                        });
    if (!computed) {
        return computed;
    }

    return context_.cancel.CheckCancelled();
}

Result<void> ClipRetargetRunner::PrepareSkeleton(AssetDiagnostic* failure) noexcept {
    if (isSkeletonReady_) {
        return Result<void>::Success();
    }

    // 계획한 뒤에 뼈대가 바뀌었을 수 있으므로 다시 찾는다.
    EditorPackageSet& set = context_.service->Packages();
    RetargetSourcePose pose(*allocator_);
    auto step = FindRetargetSourcePose(set, assets_, plan_->targetMesh, pose);
    if (step && pose.isNew) {
        step = SaveRetargetSourcePose(set, *context_.lock, assets_, pose, failure);
    }

    if (step) {
        plan_->retargetSource = pose.name;
        plan_->addsRetargetSource = false;
        isSkeletonReady_ = true;
    }

    return step;
}

Result<void> ClipRetargetRunner::WriteGroup(OpenedPackages& opened,
                                            AssetDiagnostic* failure) noexcept {
    for (LoadedClip& clip : group_) {
        if (auto checked = context_.cancel.CheckCancelled(); !checked) {
            return checked;
        }

        ClipRetargetItem& item = plan_->items[clip.item];
        if (clip.error != ErrorCode::None) {
            Fail(item, ClipRetargetIssue::RetargetFailed, clip.error);
            continue;
        }

        if (!IsBaseReady(item, true)) {
            Fail(item, ClipRetargetIssue::DependencyFailed, ErrorCode::DependencyFailed);
            continue;
        }

        if (auto written = WriteClip(clip, failure); !written) {
            return written;
        }

        if (item.state == ClipRetargetState::Written && item.overwrites) {
            opened.KeepReferencesOf(item.target);
            opened_->KeepReferencesOf(item.target);
        }
    }

    return Result<void>::Success();
}

Result<void> ClipRetargetRunner::WriteClip(LoadedClip& clip, AssetDiagnostic* failure) noexcept {
    ClipRetargetItem& item = plan_->items[clip.item];
    AssetId base;
    if (const usize* const row = rows_.Find(item.baseClip); row != nullptr) {
        base = plan_->items[*row].target;
    }

    ClipAssetWriter writer(*context_.service, *context_.lock, assets_.targetSkeleton, *allocator_);
    if (auto opened = writer.Open(item, base); !opened) {
        Fail(item, ClipRetargetIssue::WriteFailed, opened.Error());
        return Result<void>::Success();
    }

    // 자리를 쓸 수 있음을 본 뒤에야 뼈대를 바꾼다.
    if (auto prepared = PrepareSkeleton(failure); !prepared) {
        return prepared;
    }

    clip.fields.retargetSource = plan_->retargetSource;
    if (auto stored = writer.Store(item, clip); !stored) {
        Fail(item, ClipRetargetIssue::WriteFailed, stored.Error());
        return Result<void>::Success();
    }

    NoteWritten(clip);
    return Result<void>::Success();
}

Result<void> ClipRetargetRunner::RunComposition(usize index, AssetDiagnostic* failure) noexcept {
    ClipRetargetItem& item = plan_->items[index];
    if (item.state != ClipRetargetState::Planned || item.issue != ClipRetargetIssue::None) {
        return Result<void>::Success();
    }

    OpenedPackages opened(context_.service->Packages(), *allocator_);
    if (auto begun = opened.Begin(); !begun) {
        return begun;
    }

    ++readAssets_;
    CompositionAssetWriter writer(*context_.service, *context_.lock, assets_, *allocator_);
    if (auto mapped = AddClipRemaps(item, writer); !mapped) {
        const bool isShortOfMemory = mapped.Error() == ErrorCode::OutOfMemory;
        Fail(item,
             isShortOfMemory ? ClipRetargetIssue::WriteFailed : ClipRetargetIssue::DependencyFailed,
             mapped.Error());
        return Result<void>::Success();
    }

    if (auto read = writer.Open(item); !read) {
        Fail(item, ClipRetargetIssue::WriteFailed, read.Error());
        return Result<void>::Success();
    }

    // 자리를 쓸 수 있음을 본 뒤에야 뼈대를 바꾼다.
    if (auto saved = writer.SaveSlots(failure); !saved) {
        return saved;
    }

    DropSavedSlots();
    if (auto stored = writer.Store(item); !stored) {
        Fail(item, ClipRetargetIssue::WriteFailed, stored.Error());
        return Result<void>::Success();
    }

    item.state = ClipRetargetState::Written;
    (void)written_.TryPushBack(index);
    if (auto checked = writer.Check(item); !checked) {
        item.diagnostic.error = checked.Error();
        Log::Warning(LogClipRetarget, "{}: cannot check the new composition: {}",
                     item.targetPath.View(), ErrorCodeName(checked.Error()));
    }

    return Result<void>::Success();
}

Result<void> ClipRetargetRunner::AddClipRemaps(ClipRetargetItem& item,
                                               CompositionAssetWriter& writer) const noexcept {
    for (const AssetId clip : item.clips) {
        const usize* const row = rows_.Find(clip);
        if (row == nullptr) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        const ClipRetargetItem& made = plan_->items[*row];
        bool isReady = made.state == ClipRetargetState::Written;
        if (made.state == ClipRetargetState::Reused) {
            // 이미 있던 클립은 계획한 뒤에 바뀌었을 수 있다.
            auto uses =
                UsesSkeleton(context_.service->Packages(), made.target, ClipRetargetKind::Clip,
                             assets_.targetSkeleton, &item.diagnostic);
            if (!uses) {
                return Result<void>::Failure(uses.Error());
            }

            isReady = uses.Value();
        }

        if (!isReady) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        if (auto added = writer.AddRemap(clip, made.target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void ClipRetargetRunner::DropSavedSlots() noexcept {
    // 뼈대를 저장했으므로 이름 조회만 남았다. 실패하면 목록을 그대로 둔다.
    EditorPackageSet& set = context_.service->Packages();
    (void)ReadAsset<Skeleton>(set, assets_.targetSkeleton, [&](const Skeleton& skeleton) noexcept {
        for (usize index = plan_->newSlots.Size(); index != 0; --index) {
            const Name slot = plan_->newSlots[index - 1].slot;
            if (FindAnimationSlotGroup(skeleton, *set.Registry().Names(), slot)) {
                (void)plan_->newSlots.TryRemoveAt(index - 1, 1);
            }
        }

        return Result<void>::Success();
    });
}

void ClipRetargetRunner::NoteWritten(const LoadedClip& clip) noexcept {
    ClipRetargetItem& item = plan_->items[clip.item];
    item.state = ClipRetargetState::Written;
    item.motion = clip.made.issues;
    item.lostTranslation = clip.made.lostTranslation;
    item.droppedTransformCurves = clip.droppedTransformCurves;
    (void)written_.TryPushBack(clip.item);
    if (item.lostTranslation.IsNone()) {
        return;
    }

    auto bone = context_.service->Packages().Registry().Names()->Acquire(item.lostTranslation);
    Log::Warning(LogClipRetarget,
                 "{}: the skeleton ignores the translation tracks of the bone {}, so the clip "
                 "does not move it",
                 item.targetPath.View(), bone ? bone.Value().View() : StringView("?"));
}

void ClipRetargetRunner::CollectClosed() noexcept {
    if (readAssets_ < AssetsPerCollect) {
        return;
    }

    // 거두지 못해도 만든 에셋은 온전하다. 다음 묶음 뒤에 다시 한다.
    EditorPackageSet& set = context_.service->Packages();
    if (auto collected = set.Registry().Collect(set.Access(), context_.scheduler); !collected) {
        Log::Warning(LogClipRetarget, "Cannot free the memory of the closed packages: {}",
                     ErrorCodeName(collected.Error()));
        return;
    }

    readAssets_ = 0;
}

void ClipRetargetRunner::RemoveCreated() noexcept {
    // 쓰는 클립이 앞에 있으므로 뒤에서부터 지우면 가리키는 것이 남지 않는다.
    const ProjectLayout& layout = context_.service->Packages().Layout();
    for (usize count = written_.Size(); count != 0; --count) {
        ClipRetargetItem& item = plan_->items[written_[count - 1]];
        if (item.overwrites || isKept_[written_[count - 1]]) {
            KeepUsed(item);
            continue;
        }

        // 엔진 폴더의 에셋은 force가 있어야 지운다. 이번에 만든 것이라 다른 에셋이 쓰지 않는다.
        auto path = layout.ParsePath(item.targetPath.View());
        const bool isForced = path && layout.IsEngineOwned(layout.MountOf(path.Value()));
        AssetDeleteResult result(*allocator_);
        auto removed =
            context_.service->Delete(*context_.lock, item.targetPath.View(), isForced, result);
        if (!removed) {
            Log::Error(LogClipRetarget, "{}: cannot remove the new asset: {}",
                       item.targetPath.View(), ErrorCodeName(removed.Error()));
            continue;
        }

        item.state = ClipRetargetState::Removed;
        item.target = AssetId{};
    }
}

void ClipRetargetRunner::KeepUsed(const ClipRetargetItem& item) noexcept {
    if (const usize* const base = rows_.Find(item.baseClip); base != nullptr) {
        isKept_[*base] = true;
    }

    for (const AssetId clip : item.clips) {
        isKept_[*rows_.Find(clip)] = true;
    }
}

} // namespace rocks::clip_retarget
