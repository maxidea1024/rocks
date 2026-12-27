#include "ClipRetargetRunner.h"

#include "AssetAccess.h"
#include "ClipRetargetLog.h"
#include "OpenedPackages.h"
#include "RetargetSourcePose.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetService.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetBuildOptions.h>
#include <PoseRetarget/RetargetTemplate.h>
#include <PoseRetargetTools/ClipRetarget.h>
#include <Progress/ProgressParallelFor.h>
#include <Progress/ProgressScope.h>
#include <Task/WorkerScheduler.h>

namespace rocks::clip_retarget {

ClipRetargetRunner::ClipRetargetRunner(const ClipRetargetContext& context, ClipRetargetPlan& plan,
                                       Allocator& allocator) noexcept
    : context_(context), plan_(&plan), allocator_(&allocator), rows_(allocator), group_(allocator),
      written_(allocator) {
}

Result<void> ClipRetargetRunner::Run(AssetDiagnostic* failure) noexcept {
    auto step = Result<void>::Success();
    {
        OpenedPackages opened(context_.service->Packages(), *allocator_);
        step = opened.Begin();
        if (step) {
            step = RunOpened(failure);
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
        if (step) {
            step = RunGroup(next, groupSize, progress, failure);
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

    return written_.TryReserve(plan_->items.Size());
}

Result<void> ClipRetargetRunner::BuildRig(AssetDiagnostic* failure) noexcept {
    EditorPackageSet& set = context_.service->Packages();
    if (auto opened =
            assets_.Open(set, plan_->retarget, plan_->sourceMesh, plan_->targetMesh, failure);
        !opened) {
        return opened;
    }

    RetargetBuildOptions options;
    options.usesDefaultProfiles = plan_->usesDefaultProfiles;
    options.profiles = plan_->profiles.View();
    auto made =
        BuildRetargetTemplate(set.Registry(), set.Access(), assets_.retarget, *allocator_, options);
    if (!made) {
        Log::Error(LogClipRetarget, "Cannot build the retarget {}: {}", plan_->retarget,
                   ErrorCodeName(made.Error()));
        return FailAsset<void>(failure, AssetDiagnosticCode::None, made.Error(), plan_->retarget);
    }

    template_ = Move(made).Value();
    auto step = ReadAsset<SkeletalMesh>(
        set, assets_.sourceMesh, [&](const SkeletalMesh& sourceMesh) noexcept {
            return ReadAsset<SkeletalMesh>(
                set, assets_.targetMesh, [&](const SkeletalMesh& targetMesh) noexcept {
                    return ReadAsset<Skeleton>(
                        set, assets_.sourceSkeleton, [&](const Skeleton& source) noexcept {
                            return ReadAsset<Skeleton>(
                                set, assets_.targetSkeleton,
                                [&](const Skeleton& target) noexcept -> Result<void> {
                                    auto rig =
                                        ClipRetargetRig::Build(template_, {&sourceMesh, &source},
                                                               {&targetMesh, &target}, *allocator_);
                                    if (!rig) {
                                        return Result<void>::Failure(rig.Error());
                                    }

                                    rig_ = Move(rig).Value();
                                    return Result<void>::Success();
                                });
                        });
                });
        });
    if (!step) {
        return FailAsset<void>(failure, AssetDiagnosticCode::None, step.Error(), plan_->retarget);
    }

    return step;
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
    if (base.state == ClipRetargetState::Written) {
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

    Log::Error(LogClipRetarget, "{}: the clip is not made: {} ({}, {})", item.sourcePath.View(),
               ClipRetargetIssueName(item.issue), ErrorCodeName(item.diagnostic.error),
               AssetDiagnosticName(item.diagnostic.code));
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

    return WriteGroup(failure);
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

    auto loaded = LoadClip(set, assets_, rig_->Source(), template_->curves, item, clip);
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

Result<void> ClipRetargetRunner::WriteGroup(AssetDiagnostic* failure) noexcept {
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

        if (auto prepared = PrepareSkeleton(failure); !prepared) {
            return prepared;
        }

        if (auto written = WriteClip(clip); !written) {
            Fail(item, ClipRetargetIssue::WriteFailed, written.Error());
            continue;
        }

        item.state = ClipRetargetState::Written;
        item.motion = clip.made.issues;
        item.droppedTransformCurves = clip.droppedTransformCurves;
        (void)written_.TryPushBack(clip.item);
    }

    return Result<void>::Success();
}

Result<void> ClipRetargetRunner::WriteClip(LoadedClip& clip) noexcept {
    ClipRetargetItem& item = plan_->items[clip.item];
    AssetId base;
    if (const usize* const row = rows_.Find(item.baseClip); row != nullptr) {
        base = plan_->items[*row].target;
    }

    clip.fields.retargetSource = plan_->retargetSource;
    ClipAssetWriter writer(*context_.service, *context_.lock, assets_.targetSkeleton, *allocator_);
    return writer.Write(item, clip, base);
}

void ClipRetargetRunner::RemoveCreated() noexcept {
    // 기준 클립이 앞에 있으므로 뒤에서부터 지우면 가리키는 것이 남지 않는다.
    for (usize count = written_.Size(); count != 0; --count) {
        ClipRetargetItem& item = plan_->items[written_[count - 1]];
        if (item.overwrites) {
            continue;
        }

        AssetDeleteResult result(*allocator_);
        auto removed =
            context_.service->Delete(*context_.lock, item.targetPath.View(), false, result);
        if (!removed) {
            Log::Error(LogClipRetarget, "{}: cannot remove the new clip: {}",
                       item.targetPath.View(), ErrorCodeName(removed.Error()));
            continue;
        }

        item.state = ClipRetargetState::Removed;
        item.target = AssetId{};
    }
}

} // namespace rocks::clip_retarget
